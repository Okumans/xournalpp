/*
 * Xournal++
 *
 * Press, drag, release and cancel handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>     // for uint64_t
#include <deque>       // for deque
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <unordered_map>
#include <unordered_set>

#include <gtk/gtk.h>  // for GtkWidget, GtkGesture, GtkEventController

#include "util/Point.h"  // for Point

#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue, QueuedAreaEvent

namespace xoj::blocks {

/// Handles primary press, drag moves, release, cancel, Escape/window-active guards and per-drag `g` tables
class AreaDrag final {
public:
    struct Hooks {
        std::function<void()> onPrimaryPressed;
        std::function<void(xoj::util::Point<double>, AreaDevice, bool)> onPointerSeen;
        std::function<void()> onDragStarted;
        std::function<void()> onDragEnded;
        std::function<void(GtkGesture*)> onClickAttached;
    };

    AreaDrag(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, Hooks hooks);
    ~AreaDrag();

    AreaDrag(const AreaDrag&) = delete;
    AreaDrag& operator=(const AreaDrag&) = delete;

    void sync(bool wantPress);
    void detach();
    void cancel(bool resetControllers);
    void handleBlockedHead(const QueuedAreaEvent& head);
    void clearOnStopped();
    void drainUnfinishedDrags();
    std::shared_ptr<const AreaPainter> painterFor(const QueuedAreaEvent& item) const;

    /// Flushes a frame-bundled move. @return false if the widget died or the move was queued while busy
    bool flushFrameMove();

    void dispatchPress(const QueuedAreaEvent& item);
    void dispatchMove(const QueuedAreaEvent& item);
    void dispatchRelease(const QueuedAreaEvent& item);
    void dispatchCancel(const QueuedAreaEvent& item);

    bool isDragging() const { return dragging; }
    bool hasPendingMove() const { return pendingMove.has_value(); }
    GtkGesture* clickGesture() const { return click; }

private:
    struct DragRecord {
        std::shared_ptr<const void> data;
        std::shared_ptr<const AreaPainter> painter;  ///< Last painter that still had `press` for this drag
    };
    struct PendingMove {
        uint64_t dragId = 0;
        AreaEvent event;
    };

    void ensureControllers(bool need);
    void attachGuards();
    void detachGuards();
    void resetControllers();

    void onPressed(GtkGestureClick* gesture, gint nPress, gdouble x, gdouble y);
    void onDragUpdate(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY);
    void onDragEnd(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY);
    void onReleased(GtkEventController* ctrl, double x, double y);
    void onGestureCancel(GtkGesture* gesture, GdkEventSequence* seq);
    void runMove(uint64_t dragId, const AreaEvent& event);

    GtkWidget* const widget;
    const AreaInputHost& host;
    AreaQueue& queue;
    Hooks hooks;

    GtkGesture* click = nullptr;
    GtkGesture* drag = nullptr;

    // Attached to the toplevel only while a drag is in progress
    GtkWidget* dragRoot = nullptr;
    GtkEventController* escapeController = nullptr;
    gulong activeSignal = 0;

    bool dragging = false;
    uint64_t nextDragId = 0;
    uint64_t liveDragId = 0;
    xoj::util::Point<double> dragStart{};
    int dragClicks = 1;
    AreaDevice dragDevice = AreaDevice::MOUSE;
    GdkEventSequence* dragSequence = nullptr;

    std::unordered_map<uint64_t, DragRecord> dragTables;  ///< `g` and painter per active drag, survives setContent
    std::unordered_set<uint64_t> failedDrags;
    std::optional<PendingMove> pendingMove;
};

}  // namespace xoj::blocks
