#include "TextFieldKeys.h"

#include <string>

#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "util/raii/GObjectSPtr.h"           // for GObjectSPtr

namespace xoj::keys {
namespace {

constexpr auto MODIFIERS_THAT_DO_NOT_TYPE = GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK;

/// Calls f(detailedActionName, key, mods) for every accelerator registered on the application, until it returns true
template <class Fun>
bool anyAccelerator(GtkApplication* app, Fun f) {
    char** actions = gtk_application_list_action_descriptions(app);
    bool found = false;
    for (char** action = actions; !found && *action; ++action) {
        char** accels = gtk_application_get_accels_for_action(app, *action);
        for (char** accel = accels; !found && *accel; ++accel) {
            guint key = 0;
            GdkModifierType mods{};
            found = gtk_accelerator_parse(*accel, &key, &mods) && f(*action, key, mods);
        }
        g_strfreev(accels);
    }
    g_strfreev(actions);
    return found;
}

/// The accelerator the event matches is one the field keeps
bool isFieldKey(GtkApplication* app, GdkEvent* event) {
    // As GTK does: an exact match wins over a partial one (e.g. a key of another layout group)
    for (auto wanted: {GDK_KEY_MATCH_EXACT, GDK_KEY_MATCH_PARTIAL}) {
        bool matched = false;
        const bool kept = anyAccelerator(app, [&](const char*, guint key, GdkModifierType mods) {
            if (gdk_key_event_matches(event, key, mods) != wanted) {
                return false;
            }
            matched = true;
            return textFieldKeepsAccelerator(app, key, mods);
        });
        if (matched) {
            return kept;
        }
    }
    return false;
}

gboolean keyPressed(GtkEventControllerKey* controller, guint, guint, GdkModifierType, gpointer) {
    auto* window = GTK_WINDOW(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller)));
    GtkWidget* focus = gtk_window_get_focus(window);
    GtkApplication* app = gtk_window_get_application(window);
    // A drawing area of a plugin takes all keys without Ctrl, Alt or Super, and says so itself
    if (focus && gtk_widget_has_css_class(focus, "blocks-drawing") &&
        gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller))) {
        return gtk_event_controller_key_forward(controller, focus);
    }
    // A label of a text to read, with a part of it marked: its Ctrl+C is the one of a field
    const bool marked =
            focus && GTK_IS_LABEL(focus) && gtk_label_get_selection_bounds(GTK_LABEL(focus), nullptr, nullptr);
    if (!app || !focus || !(GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus) || marked) ||
        !isFieldKey(app, gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller)))) {
        return false;
    }
    gtk_event_controller_key_forward(controller, focus);
    return true;  // also when the field did nothing with it: the accelerator must not run
}

}  // namespace

bool textFieldKeepsAccelerator(GtkApplication* app, guint key, GdkModifierType mods) {
    if (!(mods & MODIFIERS_THAT_DO_NOT_TYPE) && gdk_keyval_to_unicode(key) != 0) {
        return true;
    }
    return anyAccelerator(app, [&](const char* action, guint otherKey, GdkModifierType otherMods) {
        return otherKey == key && otherMods == mods && ActionDatabase::isTextEditingAction(action);
    });
}

void giveTextFieldsTheirKeys(GtkWindow* window) {
    GtkEventController* keys = gtk_event_controller_key_new();
    // Capture, and added after GTK's own accelerator controller: it runs before it
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(keyPressed), nullptr);
    // GTK gives the release only to the controller which took the press
    g_signal_connect(keys, "key-released",
                     G_CALLBACK(+[](GtkEventControllerKey* controller, guint, guint, GdkModifierType, gpointer) {
                         GtkWidget* focus = gtk_window_get_focus(
                                 GTK_WINDOW(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller))));
                         if (focus && gtk_widget_has_css_class(focus, "blocks-drawing") &&
                             gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(controller))) {
                             gtk_event_controller_key_forward(controller, focus);
                         }
                     }),
                     nullptr);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
}

}  // namespace xoj::keys
