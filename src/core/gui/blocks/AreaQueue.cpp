/*
 * Xournal++
 *
 * Ordered event queue, frame scheduler and error deferral for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaQueue.h"

#include <algorithm>  // for erase_if
#include <chrono>     // for steady_clock
#include <utility>    // for move

#include "AreaClock.h"  // for AreaClock

namespace xoj::blocks {

AreaQueue::AreaQueue(GtkWidget* widget, const AreaInputHost& host, Hooks hooks):
        widget(widget), host(host), hooks(std::move(hooks)) {}

AreaQueue::~AreaQueue() { stop(); }

void AreaQueue::setHandler(AreaHandler kind, HandlerFn fn) { handlers[static_cast<size_t>(kind)] = std::move(fn); }

void AreaQueue::push(QueuedAreaEvent item) {
    queue.push_back(std::move(item));
    schedule();
}

void AreaQueue::pushFront(QueuedAreaEvent item) {
    queue.push_front(std::move(item));
    schedule();
}

void AreaQueue::enqueueMove(uint64_t dragId, const AreaEvent& event) {
    if (!mergeTrailingMove(dragId, event)) {
        queue.push_back({AreaHandler::MOVE, dragId, event});
    }
    schedule();
}

bool AreaQueue::mergeTrailingMove(uint64_t dragId, const AreaEvent& event) {
    if (!queue.empty() && queue.back().handler == AreaHandler::MOVE && queue.back().dragId == dragId) {
        queue.back().event = event;
        return true;
    }
    return false;
}

void AreaQueue::enqueueKeyRepeat(uint64_t keyId, const AreaEvent& event) {
    for (auto& item: queue) {
        if (item.handler == AreaHandler::KEY && item.dragId == keyId && item.event.repeated) {
            item.event = event;
            schedule();
            return;
        }
    }
    queue.push_back({AreaHandler::KEY, keyId, event});
    schedule();
}

bool AreaQueue::eraseDrag(uint64_t dragId) {
    const auto isDragHandler = [](AreaHandler h) {
        return h == AreaHandler::PRESS || h == AreaHandler::MOVE || h == AreaHandler::RELEASE ||
               h == AreaHandler::CANCEL;
    };
    const size_t removedPress = std::erase_if(queue, [dragId](const QueuedAreaEvent& q) {
        return q.dragId == dragId && q.handler == AreaHandler::PRESS;
    });
    std::erase_if(queue, [&](const QueuedAreaEvent& q) { return q.dragId == dragId && isDragHandler(q.handler); });
    return removedPress > 0;
}

void AreaQueue::replaceDragWithCancel(uint64_t dragId) {
    std::erase_if(queue, [dragId](const QueuedAreaEvent& q) {
        return q.dragId == dragId && (q.handler == AreaHandler::MOVE || q.handler == AreaHandler::RELEASE);
    });
    queue.push_front({AreaHandler::CANCEL, dragId, {}});
}

bool AreaQueue::eraseQueuedKey(uint64_t keyId, bool onlyRepeats) {
    if (onlyRepeats) {
        std::erase_if(queue, [keyId](const QueuedAreaEvent& q) {
            return q.dragId == keyId && q.handler == AreaHandler::KEY && q.event.repeated;
        });
        return false;
    }
    const size_t removedInitial = std::erase_if(queue, [keyId](const QueuedAreaEvent& q) {
        return q.dragId == keyId && q.handler == AreaHandler::KEY && !q.event.repeated;
    });
    std::erase_if(queue, [keyId](const QueuedAreaEvent& q) {
        return q.dragId == keyId && (q.handler == AreaHandler::KEY || q.handler == AreaHandler::KEY_UP);
    });
    return removedInitial > 0;
}

void AreaQueue::requestFrame() {
    if (!frameTick && gtk_widget_get_mapped(widget)) {
        frameTick = gtk_widget_add_tick_callback(
                widget,
                +[](GtkWidget*, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<AreaQueue*>(d);
                    self->frameTick = 0;
                    self->onFrame();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void AreaQueue::stopFrame() {
    if (frameTick) {
        gtk_widget_remove_tick_callback(widget, frameTick);
        frameTick = 0;
    }
}

void AreaQueue::stop() {
    stopFrame();
    queueSource.cancel();
    freeRetry.cancel();
}

void AreaQueue::noteCallResult(AreaHandler handler, const std::shared_ptr<const AreaPainter>& painter,
                               const AreaCallResult& res, bool pointerDown) {
    if (!res.ran) {
        return;
    }
    std::string& remembered = host.lastError(handler);
    if (res.ok) {
        remembered.clear();
        return;
    }
    if (res.error.empty() || res.error == remembered) {
        return;
    }
    remembered = res.error;
    if (pointerDown) {
        pendingError = res.error;
    } else if (painter) {
        painter->reportError(res.error);
    }
}

void AreaQueue::flushPendingError(const std::shared_ptr<const AreaPainter>& painter) {
    if (!pendingError.empty() && painter) {
        std::string msg = std::move(pendingError);
        pendingError.clear();
        painter->reportError(msg);
    }
}

std::shared_ptr<const AreaPainter> AreaQueue::painterFor(const QueuedAreaEvent& item) const {
    if (hooks.painterFor) {
        if (auto p = hooks.painterFor(item)) {
            return p;
        }
    }
    return host.painter();
}

void AreaQueue::schedule() {
    if (queueSource || queue.empty()) {
        return;
    }
    queueSource = g_idle_add_full(
            AREA_QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                auto* self = static_cast<AreaQueue*>(d);
                self->queueSource.consume();
                self->runNext();
                return G_SOURCE_REMOVE;
            },
            this, nullptr);
}

void AreaQueue::runNext() {
    if (queue.empty()) {
        if (hooks.hasPendingFrameWork && hooks.hasPendingFrameWork()) {
            requestFrame();
        }
        return;
    }

    const auto headPainter = painterFor(queue.front());
    if (!headPainter) {
        queue.pop_front();
        if (!queue.empty()) {
            schedule();
        }
        return;
    }

    if (headPainter->isBlocked() && hooks.onBlockedHead) {
        const QueuedAreaEvent head = queue.front();  // a copy: this changes the queue
        hooks.onBlockedHead(head);
        if (queue.empty()) {
            return;
        }
    }

    const auto p = painterFor(queue.front());
    if (!p) {
        queue.pop_front();
        if (!queue.empty()) {
            schedule();
        }
        return;
    }

    // Peek without popping while busy so later events stay strictly behind the head
    if (!p->isFree()) {
        if (!waitingForFree) {
            waitingForFree = true;
            if (!waitUntilAreaFree(p, freeRetry, alive.bind([this]() {
                    waitingForFree = false;
                    schedule();
                }))) {
                waitingForFree = false;
                queue.clear();
                if (hooks.onPluginStopped) {
                    hooks.onPluginStopped();
                }
                flushPendingError(p);
            }
        }
        return;
    }

    waitingForFree = false;
    const QueuedAreaEvent next = queue.front();
    queue.pop_front();

    const auto stillHere = alive.token();
    const auto idx = static_cast<size_t>(next.handler);
    const auto started = std::chrono::steady_clock::now();
    if (idx < handlers.size() && handlers[idx]) {
        handlers[idx](next);
    }
    if (!stillHere) {
        return;
    }
    // These never wait, but what comes after a slow one does
    AreaClock::recordWork(widget, std::chrono::steady_clock::now() - started);
    // One discrete event per turn so BlockView::update (priority 100) runs between setContent and the next event
    if (!queue.empty()) {
        schedule();
    } else if (hooks.hasPendingFrameWork && hooks.hasPendingFrameWork()) {
        requestFrame();
    }
}

void AreaQueue::onFrame() {
    if (!queue.empty()) {
        // Keep queued events ahead of frame-bundled work without spinning frames while waiting
        if (!waitingForFree) {
            schedule();
        }
        return;
    }
    if (hooks.onFrameTick) {
        hooks.onFrameTick();
    }
}

}  // namespace xoj::blocks
