#include "HeldKeys.h"

#include <unordered_map>  // for unordered_map

namespace xoj::gui {

namespace {
constexpr const char* HELD = "xoj-held-keys";

/// Belongs to a window: the keys which are down, and whether they have repeated themselves
using Held = std::unordered_map<guint, bool>;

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
                     G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint, GdkModifierType, gpointer) {
                         if (Held* held = heldIn(GTK_ROOT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys))));
                             held && HeldKeys::isPress(key)) {
                             if (const auto [at, isNew] = held->try_emplace(key, false); !isNew) {
                                 at->second = true;
                             }
                         }
                         return gboolean(false);
                     }),
                     nullptr);
    g_signal_connect(keys, "key-released",
                     G_CALLBACK(+[](GtkEventControllerKey* keys, guint key, guint, GdkModifierType, gpointer) {
                         if (Held* held =
                                     heldIn(GTK_ROOT(gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(keys))))) {
                             held->erase(key);
                         }
                     }),
                     nullptr);
    gtk_widget_add_controller(GTK_WIDGET(window), keys);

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

void HeldKeys::watch(GtkWidget* widget) {
    listenTo(gtk_widget_get_root(widget));
    g_signal_connect(widget, "notify::root", G_CALLBACK(+[](GtkWidget* widget, GParamSpec*, gpointer) {
                         listenTo(gtk_widget_get_root(widget));
                     }),
                     nullptr);
}

bool HeldKeys::isRepeat(GtkWidget* widget, guint key) {
    const Held* held = heldIn(gtk_widget_get_root(widget));
    const auto at = held ? held->find(key) : Held::const_iterator();
    return held && at != held->end() && at->second;
}

}  // namespace xoj::gui
