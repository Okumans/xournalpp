#include "PopoverShortcuts.h"

#include <string>  // for string

#include "enums/Action.enum.h"  // for Action, Action_toString

namespace {

/// Whether one of the shortcuts which are set now for this action matches the key, this well
bool matches(GtkApplication* app, const char* action, GdkEvent* event, GdkKeyMatch how) {
    char** accels = gtk_application_get_accels_for_action(app, action);
    bool found = false;
    for (char** accel = accels; *accel && !found; ++accel) {
        guint key = 0;
        GdkModifierType mods{};
        found = gtk_accelerator_parse(*accel, &key, &mods) && gdk_key_event_matches(event, key, mods) == how;
    }
    g_strfreev(accels);
    return found;
}

gboolean onKey(GtkEventControllerKey* controller, guint, guint, GdkModifierType, gpointer data) {
    auto* popover = GTK_WIDGET(data);
    GtkRoot* root = gtk_widget_get_root(popover);
    GtkApplication* app = root ? gtk_window_get_application(GTK_WINDOW(root)) : nullptr;
    GdkEvent* event = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller));
    if (!app || !event) {
        return false;
    }
    // An exact match first: Ctrl+Shift+Z is redo, also where it matches Ctrl+Z in part
    for (const GdkKeyMatch how: {GDK_KEY_MATCH_EXACT, GDK_KEY_MATCH_PARTIAL}) {
        for (const Action action: {Action::UNDO, Action::REDO}) {
            const std::string name = std::string("win.") + Action_toString(action);
            if (matches(app, name.c_str(), event, how)) {
                gtk_widget_activate_action(popover, name.c_str(), nullptr);  // Nothing happens if it is disabled
                return true;
            }
        }
    }
    return false;
}

}  // namespace

void xoj::stylebar::passUndoAndRedo(GtkPopover* popover) {
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_BUBBLE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(onKey), popover);
    gtk_widget_add_controller(GTK_WIDGET(popover), keys);
}
