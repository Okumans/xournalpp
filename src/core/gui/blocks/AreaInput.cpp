/*
 * Xournal++
 *
 * Coordinates pointer, pen, touch, hover and zoom input for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaInput.h"

#include <chrono>   // for steady_clock
#include <utility>  // for move

#include "AreaClock.h"  // for AreaClock

namespace xoj::blocks {

AreaInput::AreaInput(GtkWidget* widget, AreaInputHost hostIn):
        widget(widget),
        host(std::move(hostIn)),
        queue(widget, host,
              AreaQueue::Hooks{
                      .painterFor =
                              [this](const QueuedAreaEvent& item) {
                                  if (auto p = drag.painterFor(item)) {
                                      return p;
                                  }
                                  return keys.painterFor(item);
                              },
                      .onBlockedHead =
                              [this](const QueuedAreaEvent& head) {
                                  drag.handleBlockedHead(head);
                                  keys.handleBlockedHead(head);
                              },
                      .onPluginStopped =
                              [this]() {
                                  drag.clearOnStopped();
                                  keys.clearOnStopped();
                                  hover.clearPending();
                                  zoom.clearPending();
                              },
                      .onFrameTick = [this]() { onFrameTick(); },
                      .hasPendingFrameWork =
                              [this]() { return drag.hasPendingMove() || hover.hasPending() || zoom.hasPending(); },
              }),
        hover(widget, host, queue, [this]() { return drag.isDragging(); }),
        drag(widget, host, queue,
             AreaDrag::Hooks{
                     .onPrimaryPressed = [this]() { keys.grabFocus(); },
                     .onPointerSeen = [this](xoj::util::Point<double> pos, AreaDevice dev,
                                             bool updateDev) { hover.notePointer(pos, dev, updateDev); },
                     .onDragStarted = [this]() { hover.clearPending(); },
                     .onDragEnded = [this]() { hover.scheduleRehover(); },
                     .onClickAttached =
                             [this](GtkGesture* click) {
                                 if (GtkGesture* z = zoom.zoomGesture()) {
                                     gtk_gesture_group(z, click);  // The first one joins the group of the second
                                 }
                             },
             }),
        zoom(widget, host, queue,
             AreaZoom::Hooks{
                     .cancelActiveDrag = [this]() { drag.cancel(false); },
                     .fallbackPosition = [this]() { return hover.fallbackPosition(); },
                     .onZoomAttached =
                             [this](GtkGesture* z) {
                                 if (GtkGesture* click = drag.clickGesture()) {
                                     gtk_gesture_group(z, click);  // The first one joins the group of the second
                                 }
                             },
             }),
        keys(widget, host, queue),
        ticker(widget, host, queue) {
    queue.setHandler(AreaHandler::PRESS, [this](const QueuedAreaEvent& item) { drag.dispatchPress(item); });
    queue.setHandler(AreaHandler::MOVE, [this](const QueuedAreaEvent& item) { drag.dispatchMove(item); });
    queue.setHandler(AreaHandler::RELEASE, [this](const QueuedAreaEvent& item) { drag.dispatchRelease(item); });
    queue.setHandler(AreaHandler::CANCEL, [this](const QueuedAreaEvent& item) { drag.dispatchCancel(item); });
    queue.setHandler(AreaHandler::KEY, [this](const QueuedAreaEvent& item) { keys.dispatchKey(item); });
    queue.setHandler(AreaHandler::KEY_UP, [this](const QueuedAreaEvent& item) { keys.dispatchKeyUp(item); });
}

AreaInput::~AreaInput() {
    ticker.detach();
    drag.cancel(false);
    keys.releaseAllLive();
    queue.clear();
    drag.drainUnfinishedDrags();
    keys.drainUnfinishedKeys();
    keys.detach();
    zoom.detach();
    drag.detach();
    hover.detach();
    queue.stop();
}

void AreaInput::sync() {
    const auto p = host.painter();
    const bool wantPress = p && p->has(AreaHandler::PRESS);
    const bool wantHover = p && p->has(AreaHandler::HOVER);
    const bool wantZoom = p && p->has(AreaHandler::ZOOM);
    const bool wantKey = p && p->has(AreaHandler::KEY);

    drag.sync(wantPress);
    zoom.sync(wantZoom, wantPress || wantZoom);
    hover.sync(wantHover, drag.isDragging());
    keys.sync(wantKey, wantPress);
    ticker.sync();
}

void AreaInput::setSeen(bool seen) { ticker.setSeen(seen); }

void AreaInput::outOfSight() {
    keys.releaseAllLive();
    drag.cancel(true);
    host.clearOverlay();
}

void AreaInput::unmapped() {
    ticker.unmapped();
    queue.stopFrame();
    hover.unmapped();
    zoom.unmapped();
    keys.unmapped();
    drag.cancel(true);
    host.clearOverlay();
}

void AreaInput::afterDraw(bool fromHover) { hover.afterDraw(fromHover, drag.isDragging()); }

void AreaInput::cancelActiveDrag() { drag.cancel(true); }

void AreaInput::simulatePinchBegin(double cx, double cy) { zoom.beginPinch(cx, cy); }

void AreaInput::simulatePinchChange(double scale, double cx, double cy) { zoom.updatePinch(scale, cx, cy); }

void AreaInput::simulatePinchEnd() { zoom.endPinch(); }

bool AreaInput::simulateWheel(double dy, bool ctrl, double x, double y) {
    return zoom.handleWheel(dy, ctrl, x, y, false);
}

void AreaInput::onFrameTick() {
    if (!drag.hasPendingMove() && !hover.hasPending() && !zoom.hasPending()) {
        return;
    }
    // Slow ones share the time with the drawings and ticks. Only the last place counts, so nothing is lost by waiting
    if (AreaClock::deferIfQuiet(widget, this, [this, here = alive.token()]() {
            if (!here || !gtk_widget_get_mapped(widget) ||
                (!drag.hasPendingMove() && !hover.hasPending() && !zoom.hasPending())) {
                return false;
            }
            queue.requestFrame();
            return true;
        })) {
        return;
    }
    const auto stillHere = alive.token();
    const auto started = std::chrono::steady_clock::now();
    if (drag.flushFrameMove() && zoom.flushFrame(drag.isDragging())) {
        hover.flushFrame(drag.isDragging());
    }
    if (stillHere) {
        AreaClock::recordWork(widget, std::chrono::steady_clock::now() - started);
    }
}

}  // namespace xoj::blocks
