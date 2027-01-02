#include "HeldKeys.h"

#include <algorithm>      // for find_if
#include <unordered_map>  // for unordered_map

namespace xoj::gui {

namespace {
constexpr const char* HELD = "xoj-held-keys";

constexpr const char* HEARS = "xoj-held-keys-heard-by";

struct Key {
    bool repeated = false;
    guint code = 0;  ///< Of the keyboard: the letter may be another one when the key goes up, the place is not
};
/// Belongs to a window: the keys which are down
using Held = std::unordered_map<guint, Key>;

Held* heldIn(GtkRoot* window) {
    return window ? static_cast<Held*>(g_object_get_data(G_OBJECT(window), HELD)) : nullptr;
}

void listenTo(GtkRoot* window) {
    if (!window || heldIn(window)) {
        return;
    }
    auto* held = new Held();
    g_object_set_data_full(G_OBJECT(window), HELD, held, +[](gpointer d) { delete static_cast<Held*>(d); });

    // Before all others
    GtkEventController* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint code, GdkModifierType, gpointer) {
                         if (Held* held = heldIn(GTK_ROOT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys))));
                             held && key != 0) {
                             const auto existing = std::find_if(held->begin(), held->end(), [&](const auto& down) {
                                 return down.first == key || (code != 0 && down.second.code == code);
                             });
                             if (existing != held->end()) {
                                 existing->second.repeated = true;
                             } else {
                                 held->emplace(key, Key{false, code});
                             }
                         }
                         return gboolean(false);
                     }),
                     nullptr);
    g_signal_connect(
            keys, "key-released",
            G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint code, GdkModifierType, gpointer) {
                if (Held* held = heldIn(GTK_ROOT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys))))) {
                    std::erase_if(*held, [&](const auto& down) {
                        return down.first == key || (code != 0 && down.second.code == code);
                    });
                }
            }),
            nullptr);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    g_object_set_data(G_OBJECT(window), HEARS, keys);

    if (GTK_IS_WINDOW(window)) {
        g_signal_connect(window, "notify::is-active", G_CALLBACK(+[](GtkWindow* window, GParamSpec*, gpointer) {
                             if (Held* held = heldIn(GTK_ROOT(window)); held && !gtk_window_is_active(window)) {
                                 held->clear();
                             }
                         }),
                         nullptr);
    }
}
}  // namespace

bool HeldKeys::isPress(guint key) {
    return key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_ISO_Enter || key == GDK_KEY_space ||
           key == GDK_KEY_KP_Space;
}

void HeldKeys::listenFirst(GtkWidget* widget) {
    GtkRoot* window = gtk_widget_get_root(widget);
    listenTo(window);
    if (!window) {
        return;
    }
    // GTK asks what was added last first
    auto* keys = static_cast<GtkEventController*>(g_object_get_data(G_OBJECT(window), HEARS));
    g_object_ref(keys);
    gtk_widget_remove_controller(GTK_WIDGET(window), keys);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
}

void HeldKeys::watch(GtkWidget* widget) {
    listenTo(gtk_widget_get_root(widget));
    g_signal_connect(widget, "notify::root", G_CALLBACK(+[](GtkWidget* widget, GParamSpec*, gpointer) {
                         listenTo(gtk_widget_get_root(widget));
                     }),
                     nullptr);
}

bool HeldKeys::isRepeat(GtkWidget* widget, guint key, guint code) {
    const Held* held = heldIn(gtk_widget_get_root(widget));
    if (!held) {
        return false;
    }
    const auto at = std::find_if(held->begin(), held->end(), [&](const auto& down) {
        return down.first == key || (code != 0 && down.second.code == code);
    });
    return at != held->end() && at->second.repeated;
}

}  // namespace xoj::gui
