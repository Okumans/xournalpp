#include "PopoverOverCanvas.h"

#include "gui/widgets/XournalWidget.h"  // for GTK_IS_XOURNAL

namespace {

bool isIn(GtkWidget* widget, GtkWidget* parent) { return widget == parent || gtk_widget_is_ancestor(widget, parent); }

/// Whether the popover may stay open when this widget is pressed or gets the keyboard
bool goesWith(GtkPopover* popover, GtkWidget* widget) {
    // Its button closes it itself; the popover is a child of the button
    return GTK_IS_XOURNAL(widget) || isIn(widget, gtk_widget_get_parent(GTK_WIDGET(popover)));
}

void onPress(GtkGestureClick* gesture, int, double x, double y, gpointer data) {
    auto* popover = GTK_POPOVER(data);
    GtkWidget* window = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    GdkEvent* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
    if (event && gdk_event_get_surface(event) != gtk_native_get_surface(GTK_NATIVE(window))) {
        return;  // in the popover, or in one of another button
    }
    GtkWidget* pressed = gtk_widget_pick(window, x, y, GTK_PICK_DEFAULT);
    if (pressed && !goesWith(popover, pressed)) {
        gtk_popover_popdown(popover);
    }
}

gboolean onKey(GtkEventControllerKey*, guint keyval, guint, GdkModifierType, gpointer data) {
    if (keyval != GDK_KEY_Escape) {
        return false;
    }
    gtk_popover_popdown(GTK_POPOVER(data));
    return true;
}

void onFocus(GObject* window, GParamSpec*, gpointer data) {
    auto* popover = GTK_POPOVER(data);
    GtkWidget* focus = gtk_root_get_focus(GTK_ROOT(window));
    if (focus && !goesWith(popover, focus)) {
        gtk_popover_popdown(popover);
    }
}

/// What the window tells an open popover
struct Watch {
    GtkWidget* window;
    GtkEventController* controllers[2];
    gulong focusHandler;
};
constexpr const char* WATCH = "xopp-watch";

void stop(gpointer data) {
    auto* watch = static_cast<Watch*>(data);
    for (GtkEventController* c: watch->controllers) {
        // One of them may be the reason why the popover closes: it has to come back from its handler first
        g_object_ref(c);
        gtk_widget_remove_controller(watch->window, c);
        g_idle_add_once(+[](gpointer controller) { g_object_unref(controller); }, c);
    }
    g_signal_handler_disconnect(watch->window, watch->focusHandler);
    g_object_unref(watch->window);
    delete watch;
}

void onMap(GtkWidget* popover, gpointer) {
    auto* watch = new Watch{GTK_WIDGET(g_object_ref(gtk_widget_get_root(popover))), {}, 0};
    GtkGesture* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 0);
    g_signal_connect(click, "pressed", G_CALLBACK(onPress), popover);
    GtkEventController* key = gtk_event_controller_key_new();
    g_signal_connect(key, "key-pressed", G_CALLBACK(onKey), popover);
    watch->controllers[0] = GTK_EVENT_CONTROLLER(click);
    watch->controllers[1] = key;
    for (GtkEventController* c: watch->controllers) {
        gtk_event_controller_set_propagation_phase(c, GTK_PHASE_CAPTURE);
        gtk_widget_add_controller(watch->window, c);
    }
    gtk_widget_child_focus(popover, GTK_DIR_TAB_FORWARD);
    watch->focusHandler = g_signal_connect(watch->window, "notify::focus-widget", G_CALLBACK(onFocus), popover);
    g_object_set_data_full(G_OBJECT(popover), WATCH, watch, stop);
}

void onUnmap(GtkWidget* popover, gpointer) { g_object_set_data(G_OBJECT(popover), WATCH, nullptr); }

}  // namespace

void xoj::stylebar::keepOpenOverCanvas(GtkPopover* popover) {
    gtk_popover_set_autohide(popover, false);
    g_signal_connect(popover, "map", G_CALLBACK(onMap), nullptr);
    g_signal_connect(popover, "unmap", G_CALLBACK(onUnmap), nullptr);
}
