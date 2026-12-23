#include "SidebarResizer.h"

#include <algorithm>  // for clamp, max

#include <gdk/gdkkeysyms.h>  // for GDK_KEY_Left...

#include "control/settings/Settings.h"  // for Settings
#include "util/GtkUtil.h"               // for setAccessibleLabel
#include "util/i18n.h"                  // for _
#include "util/safe_casts.h"            // for round_cast

static constexpr int KEY_STEP = 10;

SidebarResizer::SidebarResizer(AdwOverlaySplitView* splitView, GtkWidget* handle, Settings* settings):
        splitView(splitView, xoj::util::ref), handle(handle, xoj::util::ref), settings(settings) {
    adw_overlay_split_view_set_min_sidebar_width(splitView, MIN_WIDTH);
    gtk_widget_set_cursor_from_name(handle, "col-resize");
    xoj::util::gtk::setAccessibleLabel(handle, _("Sidebar Width"));

    GtkGesture* drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(+[](GtkGestureDrag* g, double, double, gpointer d) {
                         auto* self = static_cast<SidebarResizer*>(d);
                         // Not for the swipe that hides the sidebar in a narrow window
                         gtk_gesture_set_state(GTK_GESTURE(g), GTK_EVENT_SEQUENCE_CLAIMED);
                         self->draggedWidth.reset();
                         self->grabOffset = self->getPointerDistance(g) - self->getShownWidth();
                     }),
                     this);
    g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag* g, double, double, gpointer d) {
                         auto* self = static_cast<SidebarResizer*>(d);
                         const int width = self->clamp(round_cast<int>(self->getPointerDistance(g) - self->grabOffset));
                         if (width != self->draggedWidth.value_or(self->getShownWidth())) {
                             self->draggedWidth = width;
                             self->show(width);
                         }
                     }),
                     this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag*, double, double, gpointer d) {
                         auto* self = static_cast<SidebarResizer*>(d);
                         if (self->draggedWidth) {
                             self->store(*self->draggedWidth);
                             self->draggedWidth.reset();
                         }
                     }),
                     this);
    addController(GTK_EVENT_CONTROLLER(drag));

    GtkGesture* click = gtk_gesture_click_new();
    g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick*, int count, double, double, gpointer d) {
                         if (count == 2) {
                             auto* self = static_cast<SidebarResizer*>(d);
                             self->draggedWidth.reset();
                             self->store(Settings::DEFAULT_SIDEBAR_WIDTH);
                         }
                     }),
                     this);
    addController(GTK_EVENT_CONTROLLER(click));
    // Both get the whole sequence
    gtk_gesture_group(click, drag);

    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(
            keys, "key-pressed",
            G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer d) -> gboolean {
                return static_cast<SidebarResizer*>(d)->keyPressed(keyval, state);
            }),
            this);
    addController(keys);

    // The window may have been resized since the last change
    GtkEventController* focus = gtk_event_controller_focus_new();
    g_signal_connect_swapped(
            focus, "enter",
            G_CALLBACK(+[](SidebarResizer* self) { self->updateAccessibleValue(self->getShownWidth()); }), this);
    addController(focus);

    this->collapsedSignalId = g_signal_connect_swapped(
            splitView, "notify::collapsed", G_CALLBACK(+[](SidebarResizer* self) { self->applySettings(); }), this);
}

SidebarResizer::~SidebarResizer() {
    g_signal_handler_disconnect(this->splitView.get(), this->collapsedSignalId);
    // The widget can outlive this
    GListModel* controllers = gtk_widget_observe_controllers(this->handle.get());
    for (guint i = 0; i < g_list_model_get_n_items(controllers); ++i) {
        auto* controller = static_cast<GtkEventController*>(g_list_model_get_item(controllers, i));
        g_signal_handlers_disconnect_by_data(controller, this);
        g_object_unref(controller);
    }
    g_object_unref(controllers);
}

void SidebarResizer::addController(GtkEventController* controller) {
    gtk_widget_add_controller(this->handle.get(), controller);
}

void SidebarResizer::applySettings() {
    const bool right = this->settings->isSidebarOnRight();
    adw_overlay_split_view_set_sidebar_position(this->splitView.get(), right ? GTK_PACK_END : GTK_PACK_START);
    gtk_widget_set_halign(this->handle.get(), right ? GTK_ALIGN_START : GTK_ALIGN_END);
    show(this->settings->getSidebarWidth());
}

int SidebarResizer::getShownWidth() const {
    return gtk_widget_get_width(adw_overlay_split_view_get_sidebar(this->splitView.get()));
}

int SidebarResizer::getMaxWidth() const {
    if (adw_overlay_split_view_get_collapsed(this->splitView.get())) {
        return MAX_OVERLAY_WIDTH;
    }
    const double available = gtk_widget_get_width(GTK_WIDGET(this->splitView.get()));
    return std::max(
            MIN_WIDTH,
            floor_cast<int>(available * adw_overlay_split_view_get_sidebar_width_fraction(this->splitView.get())));
}

int SidebarResizer::clamp(int width) const { return std::clamp(width, MIN_WIDTH, getMaxWidth()); }

void SidebarResizer::show(int width) {
    // Beside the canvas, the split view itself limits the width to its fraction of the window. Over the canvas it
    // would take the maximum whatever the size of the window.
    if (adw_overlay_split_view_get_collapsed(this->splitView.get())) {
        width = std::min(width, MAX_OVERLAY_WIDTH);
    }
    adw_overlay_split_view_set_max_sidebar_width(this->splitView.get(), std::max(width, MIN_WIDTH));
    updateAccessibleValue(clamp(width));
}

void SidebarResizer::store(int width) {
    this->settings->setSidebarWidth(width);
    show(width);
}

bool SidebarResizer::isOnLeftSide() const {
    const bool atStart = adw_overlay_split_view_get_sidebar_position(this->splitView.get()) == GTK_PACK_START;
    return atStart == (gtk_widget_get_direction(GTK_WIDGET(this->splitView.get())) != GTK_TEXT_DIR_RTL);
}

double SidebarResizer::getPointerDistance(GtkGestureDrag* gesture) const {
    double startX = 0;
    double startY = 0;
    double offsetX = 0;
    double offsetY = 0;
    gtk_gesture_drag_get_start_point(gesture, &startX, &startY);
    gtk_gesture_drag_get_offset(gesture, &offsetX, &offsetY);
    // The handle moves with the edge: only the split view stands still
    graphene_point_t inHandle = GRAPHENE_POINT_INIT(static_cast<float>(startX + offsetX), 0);
    graphene_point_t point = GRAPHENE_POINT_INIT(0, 0);
    auto* area = GTK_WIDGET(this->splitView.get());
    if (!gtk_widget_compute_point(this->handle.get(), area, &inHandle, &point)) {
        return getShownWidth();
    }
    return isOnLeftSide() ? point.x : gtk_widget_get_width(area) - point.x;
}

void SidebarResizer::updateAccessibleValue(int width) {
    gtk_accessible_update_property(GTK_ACCESSIBLE(this->handle.get()), GTK_ACCESSIBLE_PROPERTY_VALUE_MIN,
                                   static_cast<double>(MIN_WIDTH), GTK_ACCESSIBLE_PROPERTY_VALUE_MAX,
                                   static_cast<double>(getMaxWidth()), GTK_ACCESSIBLE_PROPERTY_VALUE_NOW,
                                   static_cast<double>(width), -1);
}

bool SidebarResizer::keyPressed(guint keyval, GdkModifierType state) {
    if ((state & gtk_accelerator_get_default_mod_mask()) != 0) {
        return false;
    }
    const int towardsCanvas = isOnLeftSide() ? KEY_STEP : -KEY_STEP;
    switch (keyval) {
        case GDK_KEY_Right:
        case GDK_KEY_KP_Right:
            store(clamp(getShownWidth() + towardsCanvas));
            return true;
        case GDK_KEY_Left:
        case GDK_KEY_KP_Left:
            store(clamp(getShownWidth() - towardsCanvas));
            return true;
        case GDK_KEY_Home:
        case GDK_KEY_KP_Home:
            store(MIN_WIDTH);
            return true;
        case GDK_KEY_End:
        case GDK_KEY_KP_End:
            store(getMaxWidth());
            return true;
        default:
            return false;
    }
}
