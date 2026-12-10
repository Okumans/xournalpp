#include "FloatingToolbox.h"

#include <algorithm>  // for max
#include <memory>     // for allocator

#include <gdk/gdk.h>      // for GdkRectangle
#include <glib-object.h>  // for G_CALLBACK, g_signal_con...
#include <graphene.h>     // for graphene_point_t

#include "control/Control.h"                 // for Control
#include "control/ToolEnums.h"               // for TOOL_FLOATING_TOOLBOX
#include "control/settings/ButtonConfig.h"   // for ButtonConfig
#include "control/settings/Settings.h"       // for Settings
#include "control/settings/SettingsEnums.h"  // for BUTTON_COUNT
#include "util/glib_casts.h"
#include "util/safe_casts.h"  // for round_cast

#include "MainWindow.h"          // for MainWindow
#include "ToolbarDefinitions.h"  // for ToolbarEntryDefintion
#include "XournalView.h"


FloatingToolbox::FloatingToolbox(MainWindow* theMainWindow, GtkOverlay* overlay) {
    this->mainWindow = theMainWindow;
    this->floatingToolbox = theMainWindow->get("floatingToolbox");
    this->floatingToolboxX = 200;
    this->floatingToolboxY = 200;
    this->floatingToolboxState = recalcSize;

    gtk_overlay_add_overlay(overlay, this->floatingToolbox);

    GtkEventController* motionCtrl = gtk_event_controller_motion_new();
    g_signal_connect(motionCtrl, "leave", xoj::util::wrap_for_g_callback_v<handleLeaveFloatingToolbox>, this);
    gtk_widget_add_controller(this->floatingToolbox, motionCtrl);

    // position overlay widgets
    g_signal_connect(overlay, "get-child-position", xoj::util::wrap_for_g_callback_v<getOverlayPosition>, this);
}


FloatingToolbox::~FloatingToolbox() = default;


void FloatingToolbox::show(int x, int y) {
    this->floatingToolboxX = x;
    this->floatingToolboxY = y;
    this->show();
}


/****
 * floatingToolboxActivated
 *  True if the user has:
 *    assigned a mouse or stylus button to bring up the floatingToolbox;
 *    or enabled tapAction and Show FloatingToolbox( prefs->DrawingArea->ActionOnToolTap );
 *    or put tools in the FloatingToolbox.
 *
 */
auto FloatingToolbox::floatingToolboxActivated() -> bool {
    Settings* settings = this->mainWindow->getControl()->getSettings();
    ButtonConfig* cfg = nullptr;

    // check if any buttons assigned to bring up toolbox
    for (unsigned int id = 0; id < BUTTON_COUNT; id++) {
        cfg = settings->getButtonConfig(id);

        if (cfg->getAction() == TOOL_FLOATING_TOOLBOX) {
            return true;  // return true
        }
    }

    // check if user can show Floating Menu with tap.
    if (settings->getDoActionOnStrokeFiltered() && settings->getStrokeFilterEnabled()) {
        return true;  // return true
    }

    return this->hasWidgets();
}


auto FloatingToolbox::hasWidgets() -> bool {
    for (int index = TBFloatFirst; index <= TBFloatLast; index++) {
        GtkWidget* toolbar = this->mainWindow->get(TOOLBAR_DEFINITIONS[index].guiName);
        if (toolbar && gtk_widget_get_first_child(toolbar) != nullptr) {
            return true;
        }
    }
    return false;
}


void FloatingToolbox::showForConfiguration() {
    if (this->floatingToolboxActivated()) {
        this->floatingToolboxState = configuration;
        this->show();
    }
}


void FloatingToolbox::show() {
    gtk_widget_set_visible(this->floatingToolbox, true);
    gtk_widget_set_visible(this->mainWindow->get("labelFloatingToolbox"), this->floatingToolboxState == configuration);
    gtk_widget_set_visible(this->mainWindow->get("showIfEmpty"),
                           this->floatingToolboxState != configuration && !hasWidgets());
}


void FloatingToolbox::hide() {
    if (this->floatingToolboxState == configuration) {
        this->floatingToolboxState = recalcSize;
    }

    gtk_widget_set_visible(this->floatingToolbox, false);
}


void FloatingToolbox::flagRecalculateSizeRequired() { this->floatingToolboxState = recalcSize; }


/**
 * getOverlayPosition - this is how we position the widget in the overlay under the mouse
 *
 * The requested location is communicated via the FloatingToolbox member variables:
 * ->floatingToolbox,		so we can operate on the right widget
 * ->floatingToolboxState,	are we configuring, resizing or just moving
 * ->floatingToolboxX,		where to display
 * ->floatingToolboxY.
 *
 */
auto FloatingToolbox::getOverlayPosition(GtkOverlay* overlay, GtkWidget* widget, GdkRectangle* allocation,
                                         FloatingToolbox* self) -> bool {
    if (widget != self->floatingToolbox) {
        return false;
    }

    allocation->x = 0;
    allocation->y = 0;
    allocation->width = gtk_widget_get_width(widget);
    allocation->height = gtk_widget_get_height(widget);

    if (self->floatingToolboxState != noChange || allocation->height < 2) {
        GtkRequisition natural;
        gtk_widget_get_preferred_size(widget, nullptr, &natural);
        allocation->width = natural.width;
        allocation->height = natural.height;
    }

    GtkWidget* scrolledWindow =
            gtk_widget_get_ancestor(self->mainWindow->getXournal()->getWidget(), GTK_TYPE_SCROLLED_WINDOW);

    switch (self->floatingToolboxState) {
        case recalcSize:
            [[fallthrough]];
        case noChange: {
            int centerX = self->floatingToolboxX - allocation->width / 2;
            int centerY = self->floatingToolboxY - allocation->height / 2;

            // Clamp to scrolled window bounds with margin
            constexpr int margin = 10;
            int minX = margin;
            int maxX = gtk_widget_get_width(scrolledWindow) - allocation->width - margin;
            int minY = margin;
            int maxY = gtk_widget_get_height(scrolledWindow) - allocation->height - margin;

            // Ensure valid clamp bounds when toolbox is larger than viewport
            maxX = std::max(maxX, minX);
            maxY = std::max(maxY, minY);

            allocation->x = std::clamp(centerX, minX, maxX);
            allocation->y = std::clamp(centerY, minY, maxY);
            self->floatingToolboxState = noChange;
            break;
        }

        case configuration:
            allocation->x = 40;
            allocation->y = 40;
            allocation->width = std::max(allocation->width + 32, 50);
            allocation->height = std::max(allocation->height, 50);
            break;
    }

    graphene_point_t src = GRAPHENE_POINT_INIT(static_cast<float>(allocation->x), static_cast<float>(allocation->y));
    graphene_point_t dst{};
    if (gtk_widget_compute_point(scrolledWindow, GTK_WIDGET(overlay), &src, &dst)) {
        allocation->x = round_cast<int>(dst.x);
        allocation->y = round_cast<int>(dst.y);
    }

    return true;
}


void FloatingToolbox::handleLeaveFloatingToolbox(GtkEventControllerMotion* /*controller*/, FloatingToolbox* self) {
    if (self->floatingToolboxState != configuration) {
        self->hide();
    }
}
