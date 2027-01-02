/*
 * Xournal++
 *
 * Pointer hover and post-draw re-hover handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaHover.h"

#include <utility>  // for move

#include "model/Drawing.h"

namespace xoj::blocks {

AreaHover::AreaHover(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, std::function<bool()> isDragging):
        widget(widget), host(host), queue(queue), isDragging(std::move(isDragging)) {}

AreaHover::~AreaHover() { detach(); }

void AreaHover::sync(bool wantHover, bool dragging) {
    if (!wantHover && !dragging) {
        pendingHover.reset();
        host.clearOverlay();
    }
    ensureController(wantHover);
}

void AreaHover::detach() { ensureController(false); }

void AreaHover::unmapped() {
    pointerInside = false;
    pendingHover.reset();
}

void AreaHover::afterDraw(bool fromHover, bool dragging) {
    if (!fromHover && pointerInside && !dragging) {
        scheduleRehover();
    }
}

void AreaHover::notePointer(xoj::util::Point<double> pos, AreaDevice device, bool updateDevice) {
    lastPointer = pos;
    if (updateDevice) {
        lastPointerDevice = device;
    }
}

void AreaHover::scheduleRehover() {
    if (!pointerInside || lastPointerDevice == AreaDevice::TOUCH) {
        return;
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::HOVER)) {
        return;
    }
    AreaEvent e = lastHoverEvent;
    e.x = lastPointer.x;
    e.y = lastPointer.y;
    e.device = lastPointerDevice;
    pendingHover = e;
    queue.requestFrame();
}

std::optional<xoj::util::Point<double>> AreaHover::fallbackPosition() const {
    if (pointerInside) {
        return lastPointer;
    }
    return std::nullopt;
}

bool AreaHover::flushFrame(bool dragging) {
    if (!pendingHover || dragging) {
        return true;
    }
    AreaEvent h = *pendingHover;
    pendingHover.reset();
    h.width = gtk_widget_get_width(widget);
    h.height = gtk_widget_get_height(widget);

    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::HOVER) || !p->isFree()) {
        return true;
    }
    const auto stillHere = queue.aliveToken();
    const uint64_t serialBefore = host.redrawSerial();
    const AreaCallResult res = p->call(AreaHandler::HOVER, h, nullptr, host.look());
    if (!stillHere) {
        reportIfAreaDied(p, res);
        return false;
    }
    if (host.redrawSerial() != serialBefore) {
        host.markHoverRedraw();
    }
    queue.noteCallResult(AreaHandler::HOVER, p, res, false);
    if (res.ok && res.ran && res.overlay && !isDragging() && pointerInside) {
        host.setOverlay(*res.overlay);
    }
    return true;
}

void AreaHover::ensureController(bool need) {
    if (need && !motion) {
        motion = gtk_event_controller_motion_new();
        g_signal_connect(motion, "enter",
                         G_CALLBACK(+[](GtkEventControllerMotion* m, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaHover*>(d)->onEnterOrMotion(m, x, y);
                         }),
                         this);
        g_signal_connect(motion, "motion",
                         G_CALLBACK(+[](GtkEventControllerMotion* m, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaHover*>(d)->onEnterOrMotion(m, x, y);
                         }),
                         this);
        g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, gpointer d) {
                             static_cast<AreaHover*>(d)->onLeave();
                         }),
                         this);
        gtk_widget_add_controller(widget, motion);
    } else if (!need && motion) {
        g_signal_handlers_disconnect_by_data(motion, this);
        gtk_widget_remove_controller(widget, motion);
        motion = nullptr;
        pointerInside = false;
    }
}

void AreaHover::onEnterOrMotion(GtkEventControllerMotion* ctrl, double x, double y) {
    auto* base = GTK_EVENT_CONTROLLER(ctrl);
    GdkEvent* ev = gtk_event_controller_get_current_event(base);
    GdkDevice* dev = gtk_event_controller_get_current_event_device(base);
    const AreaDevice device = areaDeviceOf(ev, dev, AreaDevice::MOUSE);
    if (device == AreaDevice::TOUCH) {
        return;
    }
    pointerInside = true;
    lastPointer = {x, y};
    lastPointerDevice = device;
    lastHoverEvent = makeAreaPointerEvent(widget, base, x, y, device);
    // Do not call hover while a drag is active or any pointer button is still held (e.g. after Escape or right click)
    constexpr auto ANY_BUTTON =
            GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK | GDK_BUTTON4_MASK | GDK_BUTTON5_MASK;
    if (isDragging() || (gtk_event_controller_get_current_event_state(base) & ANY_BUTTON) != 0) {
        return;
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::HOVER)) {
        return;
    }
    pendingHover = lastHoverEvent;
    queue.requestFrame();
}

void AreaHover::onLeave() {
    pointerInside = false;
    pendingHover.reset();
    if (!isDragging()) {
        host.clearOverlay();
    }
}

}  // namespace xoj::blocks
