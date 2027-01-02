/*
 * Xournal++
 *
 * Ordered event queue, frame scheduler and error deferral for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>       // for array
#include <cstddef>     // for size_t
#include <cstdint>     // for uint64_t
#include <deque>       // for deque
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <string>      // for string
#include <unordered_map>

#include <gtk/gtk.h>  // for GtkWidget, guint

#include "util/raii/AliveFlag.h"    // for AliveFlag, AliveToken
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "AreaPointer.h"  // for AreaInputHost

namespace xoj::blocks {

struct QueuedAreaEvent {
    AreaHandler handler;
    uint64_t dragId = 0;
    AreaEvent event;
};

/// Single ordered queue for discrete area events, plus one-shot frame tick scheduling and error deferral
class AreaQueue final {
public:
    using HandlerFn = std::function<void(const QueuedAreaEvent&)>;

    struct Hooks {
        std::function<std::shared_ptr<const AreaPainter>(const QueuedAreaEvent&)> painterFor;
        std::function<void(const QueuedAreaEvent&)> onBlockedHead;
        std::function<void()> onPluginStopped;
        std::function<void()> onFrameTick;
        std::function<bool()> hasPendingFrameWork;
    };

    AreaQueue(GtkWidget* widget, const AreaInputHost& host, Hooks hooks);
    ~AreaQueue();

    AreaQueue(const AreaQueue&) = delete;
    AreaQueue& operator=(const AreaQueue&) = delete;

    void setHandler(AreaHandler kind, HandlerFn fn);

    void push(QueuedAreaEvent item);
    void pushFront(QueuedAreaEvent item);
    void enqueueMove(uint64_t dragId, const AreaEvent& event);
    bool mergeTrailingMove(uint64_t dragId, const AreaEvent& event);
    /// Keeps at most one waiting repeated KEY per `keyId` so repeats do not pile up while busy
    void enqueueKeyRepeat(uint64_t keyId, const AreaEvent& event);
    /// Removes all queued drag events for `dragId`. @return true if PRESS itself had not run yet
    bool eraseDrag(uint64_t dragId);
    /// Replaces remaining MOVE/RELEASE entries for `dragId` with one CANCEL at the front
    void replaceDragWithCancel(uint64_t dragId);
    /// Removes queued KEY (and when !onlyRepeats, KEY_UP) events for `keyId`.
    /// @return true if the initial non-repeated KEY was still queued and removed
    bool eraseQueuedKey(uint64_t keyId, bool onlyRepeats);
    void clear() { queue.clear(); }

    void requestFrame();
    void stopFrame();
    void stop();

    void noteCallResult(AreaHandler handler, const std::shared_ptr<const AreaPainter>& painter,
                        const AreaCallResult& res, bool pointerDown);
    void flushPendingError(const std::shared_ptr<const AreaPainter>& painter);

    xoj::util::AliveToken aliveToken() const { return alive.token(); }

private:
    static constexpr size_t HANDLER_COUNT = static_cast<size_t>(AreaHandler::TICK) + 1;

    std::shared_ptr<const AreaPainter> painterFor(const QueuedAreaEvent& item) const;
    void schedule();
    void runNext();
    void onFrame();

    GtkWidget* const widget;
    const AreaInputHost& host;
    Hooks hooks;
    std::array<HandlerFn, HANDLER_COUNT> handlers;

    std::deque<QueuedAreaEvent> queue;
    std::string pendingError;
    xoj::util::GSourceURef queueSource;
    xoj::util::GSourceURef freeRetry;
    guint frameTick = 0;
    bool waitingForFree = false;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::blocks
