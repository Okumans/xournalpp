/*
 * Xournal++
 *
 * Keyboard focus, key and keyUp handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaKeys.h"

#include <algorithm>  // for find_if
#include <array>      // for array
#include <utility>    // for move

#include "gui/inputdevices/BareKeyShortcuts.h"  // for latinKeyval
#include "gui/widgets/HeldKeys.h"               // for HeldKeys

namespace xoj::blocks {
namespace {

constexpr auto BLOCKED_MODIFIERS = GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK;

constexpr std::array<guint, 19> MODIFIER_KEYVALS = {
        GDK_KEY_Shift_L,
        GDK_KEY_Shift_R,
        GDK_KEY_Control_L,
        GDK_KEY_Control_R,
        GDK_KEY_Alt_L,
        GDK_KEY_Alt_R,
        GDK_KEY_Super_L,
        GDK_KEY_Super_R,
        GDK_KEY_Meta_L,
        GDK_KEY_Meta_R,
        GDK_KEY_Hyper_L,
        GDK_KEY_Hyper_R,
        GDK_KEY_Caps_Lock,
        GDK_KEY_Num_Lock,
        GDK_KEY_Scroll_Lock,
        GDK_KEY_ISO_Level3_Shift,
        GDK_KEY_ISO_Level5_Shift,
        GDK_KEY_Mode_switch,
        GDK_KEY_Shift_Lock,
};

bool isModifierKeyval(guint keyval) {
    return std::find(MODIFIER_KEYVALS.begin(), MODIFIER_KEYVALS.end(), keyval) != MODIFIER_KEYVALS.end();
}

bool isNavigationOrEscape(guint keyval) {
    return keyval == GDK_KEY_Tab || keyval == GDK_KEY_ISO_Left_Tab || keyval == GDK_KEY_KP_Tab ||
           keyval == GDK_KEY_Escape;
}

std::string resolveKeyName(GtkWidget* widget, guint keyval, guint keycode, bool shift) {
    // Non-Latin letters (Thai, Cyrillic, Greek, ...) map to the Latin letter on the same physical key
    if (keyval > 0x7f && keycode != 0 && gdk_keyval_to_unicode(keyval) != 0) {
        keyval = xoj::keys::latinKeyval(gtk_widget_get_display(widget), keycode, shift ? 1 : 0, keyval);
    }
    keyval = gdk_keyval_to_lower(keyval);
    const char* name = gdk_keyval_name(keyval);
    return name ? std::string(name) : std::string();
}

}  // namespace

AreaKeys::AreaKeys(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue):
        widget(widget), host(host), queue(queue) {}

AreaKeys::~AreaKeys() { detach(); }

void AreaKeys::sync(bool wantKey, bool wantPress) {
    if (!wantKey) {
        releaseAllLive();
    }
    gtk_widget_set_focusable(widget, wantKey);
    gtk_widget_set_focus_on_click(widget, wantKey);
    ensureControllers(wantKey, wantKey && !wantPress);
}

void AreaKeys::detach() {
    detachWindowGuard();
    ensureControllers(false, false);
}

void AreaKeys::unmapped() {
    detachWindowGuard();
    releaseAllLive();
}

void AreaKeys::grabFocus() {
    if (gtk_widget_get_focusable(widget)) {
        gtk_widget_grab_focus(widget);
    }
}

void AreaKeys::ensureControllers(bool wantKey, bool wantClickToFocus) {
    if (wantKey && !keyController) {
        if (!heldKeysWatched) {
            heldKeysWatched = true;
            xoj::gui::HeldKeys::watch(widget);
        }
        xoj::gui::HeldKeys::listenFirst(widget);

        keyController = gtk_event_controller_key_new();
        g_signal_connect(keyController, "key-pressed",
                         G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint keycode, GdkModifierType state,
                                        gpointer d) -> gboolean {
                             return static_cast<AreaKeys*>(d)->onKeyPressed(keyval, keycode, state);
                         }),
                         this);
        g_signal_connect(
                keyController, "key-released",
                G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint keycode, GdkModifierType state, gpointer d) {
                    static_cast<AreaKeys*>(d)->onKeyReleased(keyval, keycode, state);
                }),
                this);
        gtk_widget_add_controller(widget, keyController);

        focusController = gtk_event_controller_focus_new();
        g_signal_connect(focusController, "enter", G_CALLBACK(+[](GtkEventControllerFocus*, gpointer d) {
                             static_cast<AreaKeys*>(d)->onFocusEnter();
                         }),
                         this);
        g_signal_connect(focusController, "leave", G_CALLBACK(+[](GtkEventControllerFocus*, gpointer d) {
                             static_cast<AreaKeys*>(d)->onFocusLeave();
                         }),
                         this);
        gtk_widget_add_controller(widget, focusController);

        sensitiveSignal = g_signal_connect(widget, "state-flags-changed",
                                           G_CALLBACK(+[](GtkWidget* w, GtkStateFlags, gpointer d) {
                                               if ((gtk_widget_get_state_flags(w) & GTK_STATE_FLAG_INSENSITIVE) != 0) {
                                                   static_cast<AreaKeys*>(d)->releaseAllLive();
                                               }
                                           }),
                                           this);
    } else if (!wantKey && keyController) {
        detachWindowGuard();
        if (sensitiveSignal) {
            g_signal_handler_disconnect(widget, sensitiveSignal);
            sensitiveSignal = 0;
        }
        g_signal_handlers_disconnect_by_data(focusController, this);
        gtk_widget_remove_controller(widget, focusController);
        focusController = nullptr;
        g_signal_handlers_disconnect_by_data(keyController, this);
        gtk_widget_remove_controller(widget, keyController);
        keyController = nullptr;
    }

    if (wantClickToFocus && !focusClick) {
        focusClick = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(focusClick), GDK_BUTTON_PRIMARY);
        g_signal_connect(focusClick, "pressed", G_CALLBACK(+[](GtkGestureClick*, gint, gdouble, gdouble, gpointer d) {
                             static_cast<AreaKeys*>(d)->grabFocus();
                         }),
                         this);
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(focusClick));
    } else if (!wantClickToFocus && focusClick) {
        g_signal_handlers_disconnect_by_data(focusClick, this);
        gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(focusClick));
        focusClick = nullptr;
    }
}

void AreaKeys::attachWindowGuard() {
    detachWindowGuard();
    GtkRoot* root = gtk_widget_get_root(widget);
    if (!root || !GTK_IS_WINDOW(root)) {
        return;
    }
    focusRoot = GTK_WIDGET(root);
    g_object_add_weak_pointer(G_OBJECT(focusRoot), reinterpret_cast<gpointer*>(&focusRoot));
    activeSignal =
            g_signal_connect(focusRoot, "notify::is-active", G_CALLBACK(+[](GtkWindow* win, GParamSpec*, gpointer d) {
                                 if (!gtk_window_is_active(win)) {
                                     static_cast<AreaKeys*>(d)->releaseAllLive();
                                 }
                             }),
                             this);
}

void AreaKeys::detachWindowGuard() {
    if (!focusRoot) {
        return;
    }
    if (activeSignal) {
        g_signal_handler_disconnect(focusRoot, activeSignal);
        activeSignal = 0;
    }
    g_object_remove_weak_pointer(G_OBJECT(focusRoot), reinterpret_cast<gpointer*>(&focusRoot));
    focusRoot = nullptr;
}

AreaEvent AreaKeys::makeKeyEvent(const std::string& name, bool shift, bool repeated) const {
    AreaEvent e;
    e.key = name;
    e.shift = shift;
    e.repeated = repeated;
    e.width = gtk_widget_get_width(widget);
    e.height = gtk_widget_get_height(widget);
    return e;
}

gboolean AreaKeys::onKeyPressed(guint keyval, guint keycode, GdkModifierType state) {
    const auto mods = state & gtk_accelerator_get_default_mod_mask();
    if ((mods & BLOCKED_MODIFIERS) != 0 || isNavigationOrEscape(keyval)) {
        return GDK_EVENT_PROPAGATE;
    }
    GdkEvent* ev = keyController ? gtk_event_controller_get_current_event(keyController) : nullptr;
    if ((ev && gdk_key_event_is_modifier(ev)) || isModifierKeyval(keyval)) {
        return GDK_EVENT_PROPAGATE;
    }

    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::KEY)) {
        return GDK_EVENT_PROPAGATE;
    }

    const bool shift = (mods & GDK_SHIFT_MASK) != 0;
    const std::string name = resolveKeyName(widget, keyval, keycode, shift);
    if (name.empty()) {
        return GDK_EVENT_PROPAGATE;
    }

    const auto found = std::find_if(liveKeys.begin(), liveKeys.end(), [&](const LiveKey& k) {
        return (keycode != 0 && k.keycode == keycode) || k.keyval == keyval || k.name == name;
    });
    if (found != liveKeys.end()) {
        queue.push({AreaHandler::KEY, found->id, makeKeyEvent(found->name, shift, true), nullptr});
        return GDK_EVENT_STOP;
    }

    // A key that was already held down before this area received focus must not arrive as repeated
    if (xoj::gui::HeldKeys::isRepeat(widget, keyval, keycode)) {
        return GDK_EVENT_STOP;
    }

    if (!p->isFree()) {
        return GDK_EVENT_STOP;
    }

    const uint64_t id = ++nextKeyId;
    liveKeys.push_back(LiveKey{id, keyval, keycode, name, shift, p});
    queue.push({AreaHandler::KEY, id, makeKeyEvent(name, shift, false), nullptr});
    return GDK_EVENT_STOP;
}

void AreaKeys::onKeyReleased(guint keyval, guint keycode, GdkModifierType state) {
    const bool shift = (state & GDK_SHIFT_MASK) != 0;
    const std::string name = resolveKeyName(widget, keyval, keycode, shift);
    const auto found = std::find_if(liveKeys.begin(), liveKeys.end(), [&](const LiveKey& k) {
        return (keycode != 0 && k.keycode == keycode) || k.keyval == keyval || (!name.empty() && k.name == name);
    });
    if (found == liveKeys.end()) {
        return;
    }
    const LiveKey released = std::move(*found);
    liveKeys.erase(found);
    queue.push({AreaHandler::KEY_UP, released.id, makeKeyEvent(released.name, shift, false), nullptr});
}

void AreaKeys::onFocusEnter() {
    xoj::gui::HeldKeys::listenFirst(widget);
    attachWindowGuard();
}

void AreaKeys::onFocusLeave() {
    detachWindowGuard();
    releaseAllLive();
}

void AreaKeys::releaseAllLive(std::shared_ptr<const AreaPainter> overridePainter) {
    if (liveKeys.empty()) {
        return;
    }
    std::vector<LiveKey> toRelease;
    toRelease.swap(liveKeys);
    for (auto& entry: toRelease) {
        if (queue.eraseQueuedKey(entry.id, /*onlyRepeats=*/false)) {
            continue;  // Initial key never ran, so no keyUp
        }
        queue.eraseQueuedKey(entry.id, /*onlyRepeats=*/true);
        auto painter = overridePainter ? overridePainter : entry.painter;
        queue.push({AreaHandler::KEY_UP, entry.id, makeKeyEvent(entry.name, entry.shift, false), std::move(painter)});
    }
}

void AreaKeys::handleBlockedHead(const QueuedAreaEvent& head) {
    if (!liveKeys.empty()) {
        releaseAllLive();
    }
    if (head.handler == AreaHandler::KEY) {
        const uint64_t id = head.dragId;
        if (queue.eraseQueuedKey(id, /*onlyRepeats=*/false)) {
            return;
        }
        if (const auto it = dispatchedKeys.find(id); it != dispatchedKeys.end()) {
            queue.eraseQueuedKey(id, /*onlyRepeats=*/true);
            queue.pushFront({AreaHandler::KEY_UP, id, makeKeyEvent(it->second.name, it->second.shift, false),
                             it->second.painter});
        }
    }
}

void AreaKeys::clearOnStopped() {
    liveKeys.clear();
    dispatchedKeys.clear();
}

void AreaKeys::drainUnfinishedKeys(const std::deque<QueuedAreaEvent>& remaining) {
    const AreaLook look = host.look();
    const auto currentPainter = host.painter();
    std::unordered_map<uint64_t, std::shared_ptr<const AreaPainter>> overrides;
    for (const auto& item: remaining) {
        if (item.handler == AreaHandler::KEY_UP && item.overridePainter) {
            overrides[item.dragId] = item.overridePainter;
        }
    }
    for (auto& [id, dispatched]: dispatchedKeys) {
        auto it = overrides.find(id);
        auto p = (it != overrides.end() && it->second)                        ? it->second :
                 (currentPainter && currentPainter->has(AreaHandler::KEY_UP)) ? currentPainter :
                                                                                dispatched.painter;
        if (p) {
            queue.flushPendingError(p);
            scheduleStandaloneAreaKeyUp(std::move(p), makeKeyEvent(dispatched.name, dispatched.shift, false), look);
        }
    }
    dispatchedKeys.clear();
    liveKeys.clear();
}

void AreaKeys::dispatchKey(const QueuedAreaEvent& item) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::KEY)) {
        return;
    }
    if (item.event.repeated && !dispatchedKeys.contains(item.dragId)) {
        return;
    }
    const auto stillHere = queue.aliveToken();
    const bool isInitial = !item.event.repeated;
    if (isInitial) {
        // Recorded before the call so block removal inside key(e) still delivers keyUp once
        dispatchedKeys[item.dragId] = DispatchedKey{item.event.key, item.event.shift, p};
    }
    const AreaCallResult res = p->call(AreaHandler::KEY, item.event, nullptr, host.look());
    if (!stillHere) {
        return;
    }
    if (isInitial && !res.ran) {
        dispatchedKeys.erase(item.dragId);
    }
    queue.noteCallResult(p, res, false);
}

void AreaKeys::dispatchKeyUp(const QueuedAreaEvent& item) {
    const auto it = dispatchedKeys.find(item.dragId);
    if (it == dispatchedKeys.end()) {
        return;
    }
    const DispatchedKey dispatched = std::move(it->second);
    dispatchedKeys.erase(it);

    const auto current = host.painter();
    const auto p = item.overridePainter                                                 ? item.overridePainter :
                   (current && current->has(AreaHandler::KEY_UP))                       ? current :
                   (dispatched.painter && dispatched.painter->has(AreaHandler::KEY_UP)) ? dispatched.painter :
                                                                                          current;
    if (!p || !p->has(AreaHandler::KEY_UP)) {
        queue.flushPendingError(p);
        return;
    }
    const auto stillHere = queue.aliveToken();
    const AreaCallResult res = p->call(AreaHandler::KEY_UP, item.event, nullptr, host.look());
    if (!stillHere) {
        return;
    }
    queue.noteCallResult(p, res, false);
    queue.flushPendingError(p);
}

}  // namespace xoj::blocks
