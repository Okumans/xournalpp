/*
 * Xournal++
 *
 * Keyboard focus, key and keyUp handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <deque>    // for deque
#include <memory>   // for shared_ptr
#include <string>   // for string
#include <unordered_map>
#include <vector>  // for vector

#include <gtk/gtk.h>  // for GtkWidget, GtkEventController, GtkGesture, guint

#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue, QueuedAreaEvent

namespace xoj::blocks {

/**
 * Handles keyboard focus, `key` and `keyUp` for a drawing area. Runs through AreaQueue in order with pointer events.
 * Leaves Tab, Shift+Tab, Escape and Ctrl/Alt/Super combinations to GTK and the app, ignores keys already held before
 * focus arrived, and guarantees `keyUp` runs once for every key whose `key` ran.
 */
class AreaKeys final {
public:
    AreaKeys(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue);
    ~AreaKeys();

    AreaKeys(const AreaKeys&) = delete;
    AreaKeys& operator=(const AreaKeys&) = delete;

    void sync(bool wantKey, bool wantPress);
    void detach();
    void unmapped();
    void grabFocus();
    void handleBlockedHead(const QueuedAreaEvent& head);
    void clearOnStopped();
    void releaseAllLive(std::shared_ptr<const AreaPainter> overridePainter = nullptr);
    void drainUnfinishedKeys(const std::deque<QueuedAreaEvent>& remaining);

    void dispatchKey(const QueuedAreaEvent& item);
    void dispatchKeyUp(const QueuedAreaEvent& item);

private:
    struct LiveKey {
        uint64_t id = 0;
        guint keyval = 0;
        guint keycode = 0;
        std::string name;
        bool shift = false;
        std::shared_ptr<const AreaPainter> painter;
    };
    struct DispatchedKey {
        std::string name;
        bool shift = false;
        std::shared_ptr<const AreaPainter> painter;
    };

    void ensureControllers(bool wantKey, bool wantClickToFocus);
    void attachWindowGuard();
    void detachWindowGuard();

    gboolean onKeyPressed(guint keyval, guint keycode, GdkModifierType state);
    void onKeyReleased(guint keyval, guint keycode, GdkModifierType state);
    void onFocusEnter();
    void onFocusLeave();

    AreaEvent makeKeyEvent(const std::string& name, bool shift, bool repeated) const;

    GtkWidget* const widget;
    const AreaInputHost& host;
    AreaQueue& queue;

    GtkEventController* keyController = nullptr;
    GtkEventController* focusController = nullptr;
    GtkGesture* focusClick = nullptr;
    gulong sensitiveSignal = 0;
    bool heldKeysWatched = false;

    // Connected to the toplevel only while this area has keyboard focus
    GtkWidget* focusRoot = nullptr;
    gulong activeSignal = 0;

    uint64_t nextKeyId = 0;
    std::vector<LiveKey> liveKeys;
    std::unordered_map<uint64_t, DispatchedKey> dispatchedKeys;
};

}  // namespace xoj::blocks
