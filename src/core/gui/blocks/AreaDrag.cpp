/*
 * Xournal++
 *
 * Press, drag, release and cancel handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaDrag.h"

#include <algorithm>  // for max
#include <utility>    // for move

#include "model/Drawing.h"

namespace xoj::blocks {

AreaDrag::AreaDrag(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, Hooks hooks):
        widget(widget), host(host), queue(queue), hooks(std::move(hooks)) {}

AreaDrag::~AreaDrag() { detach(); }

void AreaDrag::sync(bool wantPress) {
    if (wantPress) {
        if (const auto p = host.painter()) {
            for (auto& [id, rec]: dragTables) {
                rec.painter = p;
            }
        }
    } else if (dragging) {
        // The new content dropped press while a drag was live: end it cleanly with the last press painter's cancel
        cancel(true);
    }
    ensureControllers(wantPress);
}

void AreaDrag::detach() {
    detachGuards();
    ensureControllers(false);
}

void AreaDrag::ensureControllers(bool need) {
    if (need && !click) {
        click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
        drag = gtk_gesture_drag_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);

        g_signal_connect(click, "pressed",
                         G_CALLBACK(+[](GtkGestureClick* g, gint nPress, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaDrag*>(d)->onPressed(g, nPress, x, y);
                         }),
                         this);
        g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaDrag*>(d)->onReleased(GTK_EVENT_CONTROLLER(g), x, y);
                         }),
                         this);
        g_signal_connect(click, "cancel", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence* seq, gpointer d) {
                             static_cast<AreaDrag*>(d)->onGestureCancel(g, seq);
                         }),
                         this);
        g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag* g, gdouble ox, gdouble oy, gpointer d) {
                             static_cast<AreaDrag*>(d)->onDragUpdate(g, ox, oy);
                         }),
                         this);
        g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag* g, gdouble ox, gdouble oy, gpointer d) {
                             static_cast<AreaDrag*>(d)->onDragEnd(g, ox, oy);
                         }),
                         this);
        g_signal_connect(drag, "cancel", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence* seq, gpointer d) {
                             static_cast<AreaDrag*>(d)->onGestureCancel(g, seq);
                         }),
                         this);

        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
        gtk_gesture_group(click, drag);
        if (hooks.onClickAttached) {
            hooks.onClickAttached(click);
        }
    } else if (!need && click) {
        g_signal_handlers_disconnect_by_data(click, this);
        g_signal_handlers_disconnect_by_data(drag, this);
        gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(drag));
        gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(click));
        drag = nullptr;
        click = nullptr;
    }
}

void AreaDrag::attachGuards() {
    detachGuards();
    GtkRoot* root = gtk_widget_get_root(widget);
    if (!root) {
        return;
    }
    dragRoot = GTK_WIDGET(root);
    g_object_add_weak_pointer(G_OBJECT(dragRoot), reinterpret_cast<gpointer*>(&dragRoot));
    // Capture Escape on the toplevel while dragging: the area may not hold keyboard focus
    escapeController = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(escapeController, GTK_PHASE_CAPTURE);
    g_signal_connect(escapeController, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, gpointer d) -> gboolean {
                         auto* self = static_cast<AreaDrag*>(d);
                         if (key == GDK_KEY_Escape && self->dragging) {
                             self->cancel(true);
                             return GDK_EVENT_STOP;
                         }
                         return GDK_EVENT_PROPAGATE;
                     }),
                     this);
    gtk_widget_add_controller(dragRoot, escapeController);
    if (GTK_IS_WINDOW(dragRoot)) {
        activeSignal = g_signal_connect(dragRoot, "notify::is-active",
                                        G_CALLBACK(+[](GtkWindow* win, GParamSpec*, gpointer d) {
                                            auto* self = static_cast<AreaDrag*>(d);
                                            if (self->dragging && !gtk_window_is_active(win)) {
                                                self->cancel(true);
                                            }
                                        }),
                                        this);
    }
}

void AreaDrag::detachGuards() {
    if (!dragRoot) {
        return;
    }
    if (activeSignal) {
        if (g_signal_handler_is_connected(dragRoot, activeSignal)) {
            g_signal_handler_disconnect(dragRoot, activeSignal);
        }
        activeSignal = 0;
    }
    if (escapeController) {
        g_signal_handlers_disconnect_by_data(escapeController, this);
        gtk_widget_remove_controller(dragRoot, escapeController);
        escapeController = nullptr;
    }
    g_object_remove_weak_pointer(G_OBJECT(dragRoot), reinterpret_cast<gpointer*>(&dragRoot));
    dragRoot = nullptr;
}

void AreaDrag::resetControllers() {
    if (drag) {
        gtk_event_controller_reset(GTK_EVENT_CONTROLLER(drag));
    }
    if (click) {
        gtk_event_controller_reset(GTK_EVENT_CONTROLLER(click));
    }
}

void AreaDrag::onPressed(GtkGestureClick* gesture, gint nPress, gdouble x, gdouble y) {
    if (hooks.onPrimaryPressed) {
        hooks.onPrimaryPressed();
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::PRESS) || !p->isFree()) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    if (dragging) {
        return;
    }
    // Claim so ancestor scrolled windows or split views do not hijack a 1-finger drag
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);

    AreaEvent e = makeAreaPointerEvent(widget, GTK_EVENT_CONTROLLER(gesture), x, y, AreaDevice::MOUSE);
    e.startX = x;
    e.startY = y;
    e.clicks = std::max(1, static_cast<int>(nPress));

    dragging = true;
    liveDragId = ++nextDragId;
    dragStart = {x, y};
    dragClicks = e.clicks;
    dragDevice = e.device;
    dragSequence = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture));
    pendingMove.reset();
    if (hooks.onPointerSeen) {
        hooks.onPointerSeen({x, y}, e.device, e.device != AreaDevice::TOUCH);
    }
    attachGuards();
    if (hooks.onDragStarted) {
        hooks.onDragStarted();
    }
    host.clearOverlay();

    queue.push({AreaHandler::PRESS, liveDragId, e});
}

void AreaDrag::onDragUpdate(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY) {
    if (!dragging) {
        return;
    }
    const double x = dragStart.x + offsetX;
    const double y = dragStart.y + offsetY;
    if (hooks.onPointerSeen) {
        hooks.onPointerSeen({x, y}, dragDevice, false);
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::MOVE)) {
        return;
    }
    AreaEvent e = makeAreaPointerEvent(widget, GTK_EVENT_CONTROLLER(gesture), x, y, dragDevice);
    e.startX = dragStart.x;
    e.startY = dragStart.y;
    e.clicks = dragClicks;
    if (queue.mergeTrailingMove(liveDragId, e)) {
        return;
    }
    pendingMove = PendingMove{liveDragId, e};
    queue.requestFrame();
}

void AreaDrag::onDragEnd(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY) {
    if (!dragging) {
        return;
    }
    GdkEvent* ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
    const GdkEventType type = ev ? gdk_event_get_event_type(ev) : GDK_EVENT_LAST;
    if (!ev || type == GDK_GRAB_BROKEN || type == GDK_TOUCH_CANCEL) {
        cancel(false);
        return;
    }
    onReleased(GTK_EVENT_CONTROLLER(gesture), dragStart.x + offsetX, dragStart.y + offsetY);
}

void AreaDrag::onReleased(GtkEventController* ctrl, double x, double y) {
    if (!dragging) {
        return;
    }
    dragging = false;
    detachGuards();
    const uint64_t id = liveDragId;
    const AreaDevice device = dragDevice;
    const int clicks = dragClicks;
    const auto start = dragStart;
    dragSequence = nullptr;
    if (hooks.onPointerSeen) {
        hooks.onPointerSeen({x, y}, device, false);
    }

    // Never lose the final move before release (plugins with press+move and no release rely on it)
    if (pendingMove && pendingMove->dragId == id) {
        queue.enqueueMove(id, pendingMove->event);
        pendingMove.reset();
    }
    AreaEvent e = makeAreaPointerEvent(widget, ctrl, x, y, device);
    e.startX = start.x;
    e.startY = start.y;
    e.clicks = clicks;
    queue.push({AreaHandler::RELEASE, id, e});
}

void AreaDrag::onGestureCancel(GtkGesture*, GdkEventSequence* seq) {
    if (dragging && seq == dragSequence) {
        cancel(false);
    }
}

void AreaDrag::cancel(bool reset) {
    if (!dragging) {
        return;
    }
    dragging = false;
    detachGuards();
    const uint64_t id = liveDragId;
    dragSequence = nullptr;
    pendingMove.reset();
    host.clearOverlay();

    if (reset) {
        resetControllers();
    }

    // If press itself has not run yet, drop it cleanly: cancel(g) is only for a drag whose press ran
    if (queue.eraseDrag(id) || failedDrags.erase(id) > 0 || !dragTables.contains(id)) {
        queue.flushPendingError(host.painter());
        if (hooks.onDragEnded) {
            hooks.onDragEnded();
        }
        return;
    }

    queue.push({AreaHandler::CANCEL, id, {}});
}

void AreaDrag::handleBlockedHead(const QueuedAreaEvent& head) {
    if ((head.handler != AreaHandler::MOVE && head.handler != AreaHandler::RELEASE) ||
        !dragTables.contains(head.dragId)) {
        return;
    }
    const uint64_t blockedId = head.dragId;
    if (dragging && liveDragId == blockedId) {
        dragging = false;
        detachGuards();
        dragSequence = nullptr;
        pendingMove.reset();
        resetControllers();
    }
    host.clearOverlay();
    queue.replaceDragWithCancel(blockedId);
}

void AreaDrag::clearOnStopped() {
    dragTables.clear();
    failedDrags.clear();
    pendingMove.reset();
}

void AreaDrag::drainUnfinishedDrags() {
    const AreaLook look = host.look();
    const auto currentPainter = host.painter();
    for (auto& [id, rec]: dragTables) {
        auto p = (currentPainter && currentPainter->has(AreaHandler::PRESS)) ? currentPainter : rec.painter;
        if (p) {
            queue.flushPendingError(p);
            scheduleStandaloneAreaCancel(std::move(p), std::move(rec.data), look);
        }
    }
    dragTables.clear();
    failedDrags.clear();
    pendingMove.reset();
}

std::shared_ptr<const AreaPainter> AreaDrag::painterFor(const QueuedAreaEvent& item) const {
    if (item.handler != AreaHandler::CANCEL && item.handler != AreaHandler::RELEASE) {
        return nullptr;
    }
    const auto current = host.painter();
    if (current && current->has(AreaHandler::PRESS)) {
        return current;
    }
    const auto it = dragTables.find(item.dragId);
    return it != dragTables.end() ? it->second.painter : nullptr;
}

bool AreaDrag::flushFrameMove() {
    if (!pendingMove) {
        return true;
    }
    const PendingMove m = *pendingMove;
    pendingMove.reset();
    const auto p = host.painter();
    if (p && !p->isFree()) {
        queue.enqueueMove(m.dragId, m.event);
        return false;
    }
    const auto stillHere = queue.aliveToken();
    runMove(m.dragId, m.event);
    return static_cast<bool>(stillHere);
}

void AreaDrag::dispatchPress(const QueuedAreaEvent& item) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::PRESS)) {
        failedDrags.insert(item.dragId);
        return;
    }
    const auto stillHere = queue.aliveToken();
    auto dragData = p->makeDrag();
    if (!stillHere) {
        return;
    }
    dragTables[item.dragId] = DragRecord{dragData, p};
    const AreaCallResult res = p->call(AreaHandler::PRESS, item.event, dragData, host.look());
    if (!stillHere) {
        reportIfAreaDied(p, res);
        return;
    }
    queue.noteCallResult(AreaHandler::PRESS, p, res, dragging);
    if (!res.ok || !res.ran) {
        dragTables.erase(item.dragId);
        failedDrags.insert(item.dragId);
        host.clearOverlay();
        return;
    }
    if (res.overlay) {
        host.setOverlay(*res.overlay);
    }
}

void AreaDrag::dispatchMove(const QueuedAreaEvent& item) { runMove(item.dragId, item.event); }

void AreaDrag::runMove(uint64_t dragId, const AreaEvent& event) {
    if (failedDrags.contains(dragId)) {
        return;
    }
    auto tableIt = dragTables.find(dragId);
    if (tableIt == dragTables.end()) {
        return;
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::MOVE)) {
        return;
    }
    const auto stillHere = queue.aliveToken();
    const auto dragData = tableIt->second.data;
    const AreaCallResult res = p->call(AreaHandler::MOVE, event, dragData, host.look());
    if (!stillHere) {
        reportIfAreaDied(p, res);
        return;
    }
    queue.noteCallResult(AreaHandler::MOVE, p, res, dragging);
    if (!res.ok) {
        dragTables.erase(dragId);
        failedDrags.insert(dragId);
        host.clearOverlay();
        return;
    }
    if (res.ran && res.overlay) {
        host.setOverlay(*res.overlay);
    }
}

void AreaDrag::dispatchRelease(const QueuedAreaEvent& item) {
    host.clearOverlay();
    const bool failed = failedDrags.erase(item.dragId) > 0;
    bool hadDrag = false;
    DragRecord rec;
    if (auto it = dragTables.find(item.dragId); it != dragTables.end()) {
        hadDrag = true;
        rec = std::move(it->second);
        dragTables.erase(it);
    }
    const auto current = host.painter();
    if (failed || !hadDrag) {
        queue.flushPendingError(current ? current : rec.painter);
        if (!dragging && hooks.onDragEnded) {
            hooks.onDragEnded();
        }
        return;
    }
    // If content replaced press before release ran (quick click), end with cancel of the last press painter
    if (!current || !current->has(AreaHandler::PRESS)) {
        const auto p = rec.painter;
        const auto stillHere = queue.aliveToken();
        if (p && p->has(AreaHandler::CANCEL)) {
            const AreaCallResult res = p->call(AreaHandler::CANCEL, {}, rec.data, host.look());
            if (!stillHere) {
                reportIfAreaDied(p, res);
                return;
            }
            queue.noteCallResult(AreaHandler::CANCEL, p, res, false);
        }
        queue.flushPendingError(p);
        if (!dragging && hooks.onDragEnded) {
            hooks.onDragEnded();
        }
        return;
    }
    const auto stillHere = queue.aliveToken();
    if (current->has(AreaHandler::RELEASE)) {
        const AreaCallResult res = current->call(AreaHandler::RELEASE, item.event, rec.data, host.look());
        if (!stillHere) {
            reportIfAreaDied(current, res);
            return;
        }
        queue.noteCallResult(AreaHandler::RELEASE, current, res, false);
    }
    queue.flushPendingError(current);
    if (!dragging && hooks.onDragEnded) {
        hooks.onDragEnded();
    }
}

void AreaDrag::dispatchCancel(const QueuedAreaEvent& item) {
    host.clearOverlay();
    failedDrags.erase(item.dragId);
    auto tableIt = dragTables.find(item.dragId);
    const auto current = host.painter();
    if (tableIt == dragTables.end()) {
        queue.flushPendingError(current);
        if (!dragging && hooks.onDragEnded) {
            hooks.onDragEnded();
        }
        return;
    }
    DragRecord rec = std::move(tableIt->second);
    dragTables.erase(tableIt);
    const auto p = (current && current->has(AreaHandler::PRESS)) ? current : rec.painter;

    const auto stillHere = queue.aliveToken();
    if (p && p->has(AreaHandler::CANCEL)) {
        const AreaCallResult res = p->call(AreaHandler::CANCEL, {}, rec.data, host.look());
        if (!stillHere) {
            reportIfAreaDied(p, res);
            return;
        }
        queue.noteCallResult(AreaHandler::CANCEL, p, res, false);
    }
    queue.flushPendingError(p);
    if (!dragging && hooks.onDragEnded) {
        hooks.onDragEnded();
    }
}

}  // namespace xoj::blocks
