#include "SidebarPreviewBaseEntry.h"

#include <gdk/gdk.h>      // for GdkEvent, GDK_BUTTON_PRESS
#include <glib-object.h>  // for G_CALLBACK, g_object_ref
#include <gtk/gtk.h>      //

#include "control/Control.h"                // for Control
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "control/settings/Settings.h"      // for Settings
#include "gui/Shadow.h"                     // for Shadow
#include "model/XojPage.h"                  // for XojPage
#include "util/Color.h"                     // for cairo_set_source_rgbi
#include "util/i18n.h"                      // for _
#include "util/safe_casts.h"                // for floor_cast

#include "SidebarPreviewBase.h"  // for SidebarPreviewBase

static constexpr int MAX_MINIATURE_SIZE = 500;  ///< in pixels - avoid things going very wrong when pages are huge

SidebarPreviewBaseEntry::SidebarPreviewBaseEntry(SidebarPreviewBase* sidebar, const PageRef& page):
        sidebar(sidebar), page(page), button(gtk_drawing_area_new(), xoj::util::adopt) {

    updateSize();
    gtk_widget_set_focusable(this->button.get(), true);
    gtk_widget_set_cursor_from_name(this->button.get(), "pointer");

    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(this->button.get()), drawCallback, this, nullptr);

    // Left click selects the preview entry
    GtkGesture* leftClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(leftClick), GDK_BUTTON_PRIMARY);
    g_signal_connect(leftClick, "released",
                     G_CALLBACK(+[](GtkGestureClick*, gint /*n_press*/, gdouble /*x*/, gdouble /*y*/, gpointer self) {
                         static_cast<SidebarPreviewBaseEntry*>(self)->mouseButtonPressCallback();
                     }),
                     this);
    gtk_widget_add_controller(this->button.get(), GTK_EVENT_CONTROLLER(leftClick));

    // Enter/Space on the focused thumbnail does what a primary click does
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state,
                                    gpointer self) -> gboolean {
                         if (state & gtk_accelerator_get_default_mod_mask()) {
                             return false;
                         }
                         switch (keyval) {
                             case GDK_KEY_Return:
                             case GDK_KEY_KP_Enter:
                             case GDK_KEY_ISO_Enter:
                             case GDK_KEY_space:
                             case GDK_KEY_KP_Space:
                                 static_cast<SidebarPreviewBaseEntry*>(self)->mouseButtonPressCallback();
                                 return true;
                             default:
                                 return false;
                         }
                     }),
                     this);
    gtk_widget_add_controller(this->button.get(), keys);

    // Right click selects and opens the context popover menu
    GtkGesture* rightClick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rightClick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rightClick, "pressed",
                     G_CALLBACK(+[](GtkGestureClick* gesture, gint /*n_press*/, gdouble x, gdouble y, gpointer self) {
                         auto* entry = static_cast<SidebarPreviewBaseEntry*>(self);
                         entry->mouseButtonPressCallback();
                         entry->sidebar->openPreviewContextMenu(
                                 gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture)), x, y);
                     }),
                     this);
    gtk_widget_add_controller(this->button.get(), GTK_EVENT_CONTROLLER(rightClick));
}

SidebarPreviewBaseEntry::~SidebarPreviewBaseEntry() {
    this->sidebar->getControl()->getScheduler()->removeSidebar(this);
}

void SidebarPreviewBaseEntry::drawCallback(GtkDrawingArea* /*area*/, cairo_t* cr, int /*width*/, int /*height*/,
                                           gpointer userData) {
    static_cast<SidebarPreviewBaseEntry*>(userData)->paint(cr);
}

void SidebarPreviewBaseEntry::setSelected(bool selected) {
    if (this->selected == selected) {
        return;
    }
    this->selected = selected;

    gtk_widget_queue_draw(this->button.get());
}

void SidebarPreviewBaseEntry::repaint() { sidebar->getControl()->getScheduler()->addRepaintSidebar(this); }

void SidebarPreviewBaseEntry::drawLoadingPage() {
    this->buffer.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, imageWidth, imageHeight), xoj::util::adopt);

    double zoom = sidebar->getZoom();

    cairo_t* cr2 = cairo_create(this->buffer.get());
    cairo_matrix_t defaultMatrix = {0};
    cairo_get_matrix(cr2, &defaultMatrix);

    cairo_translate(cr2, Shadow::getShadowTopLeftSize() + 2, Shadow::getShadowTopLeftSize() + 2);

    cairo_scale(cr2, zoom, zoom);

    const char* txtLoading = _("Loading...");

    cairo_text_extents_t ex;
    cairo_set_source_rgb(cr2, 0.5, 0.5, 0.5);
    cairo_select_font_face(cr2, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr2, 70.0);
    cairo_text_extents(cr2, txtLoading, &ex);
    cairo_move_to(cr2, (page->getWidth() - ex.width) / 2 - ex.x_bearing,
                  (page->getHeight() - ex.height) / 2 - ex.y_bearing);
    cairo_text_path(cr2, txtLoading);

    cairo_destroy(cr2);
}

void SidebarPreviewBaseEntry::paint(cairo_t* cr) {
    double height = page->getHeight() * sidebar->getZoom();
    double width = page->getWidth() * sidebar->getZoom();

    if (this->selected) {
        Shadow::drawShadow(cr, Shadow::getShadowTopLeftSize(), Shadow::getShadowTopLeftSize(),
                           round_cast<int>(width) + 4, round_cast<int>(height) + 4);
        // Draw border
        Util::cairo_set_source_rgbi(cr, sidebar->getControl()->getSettings()->getBorderColor());
        cairo_set_line_width(cr, 2);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_BEVEL);

        cairo_rectangle(cr, Shadow::getShadowTopLeftSize() + 0.5, Shadow::getShadowTopLeftSize() + 0.5, width + 3,
                        height + 3);

        cairo_stroke(cr);
    } else {
        Shadow::drawShadow(cr, Shadow::getShadowTopLeftSize() + 2, Shadow::getShadowTopLeftSize() + 2,
                           round_cast<int>(width), round_cast<int>(height));
    }

    this->drawingMutex.lock();

    bool doRepaint = false;
    if (!this->buffer) {
        drawLoadingPage();
        doRepaint = true;
    }

    cairo_set_source_surface(cr, this->buffer.get(), 0, 0);
    cairo_paint(cr);

    this->drawingMutex.unlock();

    const auto& recolorParams = sidebar->getControl()->getSettings()->getRecolorParameters();
    auto recolor = recolorParams.recolorizeSidebarMiniatures ? std::make_optional(recolorParams.recolor) : std::nullopt;

    if (recolor) {
        // encapsulate in save/restore to limit the scope of the clip operation
        xoj::util::CairoSaveGuard const saveGuard(cr);
        cairo_rectangle(cr, Shadow::getShadowTopLeftSize() + 2, Shadow::getShadowTopLeftSize() + 2, width, height);
        // constrain the area which is painted on
        cairo_clip(cr);
        recolor->recolorCurrentCairoRegion(cr);
    }

    if (doRepaint) {
        repaint();
    }
}

void SidebarPreviewBaseEntry::updateSize() {
    this->DPIscaling = gtk_widget_get_scale_factor(this->button.get());

    const int shadowPadding = Shadow::getShadowBottomRightSize() + Shadow::getShadowTopLeftSize() + 4;
    // To avoid having a black line, we use floor rather than ceil
    this->imageWidth =
            std::min(floor_cast<int>(page->getWidth() * sidebar->getZoom()) + shadowPadding, MAX_MINIATURE_SIZE);
    this->imageHeight =
            std::min(floor_cast<int>(page->getHeight() * sidebar->getZoom()) + shadowPadding, MAX_MINIATURE_SIZE);
    gtk_widget_set_size_request(this->button.get(), imageWidth, imageHeight);
}

auto SidebarPreviewBaseEntry::getWidget() const -> GtkWidget* { return this->button.get(); }

auto SidebarPreviewBaseEntry::getWidth() const -> int { return imageWidth; }

auto SidebarPreviewBaseEntry::getHeight() const -> int { return imageHeight; }
