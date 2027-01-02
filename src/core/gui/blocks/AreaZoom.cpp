/*
 * Xournal++
 *
 * Pinch and Ctrl+wheel zoom handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaZoom.h"

#include <algorithm>  // for clamp
#include <cmath>      // for isfinite, pow
#include <utility>    // for move

namespace xoj::blocks {
namespace {

constexpr double WHEEL_ZOOM_BASE = 1.25;
constexpr double SURFACE_SCROLL_STEP_PX = 48.0;
constexpr double MIN_ZOOM_FACTOR = 0.05;
constexpr double MAX_ZOOM_FACTOR = 20.0;

}  // namespace

AreaZoom::AreaZoom(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, Hooks hooks):
        widget(widget), host(host), queue(queue), hooks(std::move(hooks)) {}

AreaZoom::~AreaZoom() { detach(); }

void AreaZoom::sync(bool wantZoom, bool wantPinchGesture) {
    if (!wantZoom) {
        zoomActive = false;
        pendingZoom.reset();
    }
    ensureZoomController(wantPinchGesture);
    ensureScrollController(wantZoom);
}

void AreaZoom::detach() {
    ensureScrollController(false);
    ensureZoomController(false);
}

void AreaZoom::unmapped() {
    zoomActive = false;
    pendingZoom.reset();
}

bool AreaZoom::flushFrame(bool dragging) {
    if (!pendingZoom) {
        return true;
    }
    AreaEvent z = *pendingZoom;
    pendingZoom.reset();
    z.width = gtk_widget_get_width(widget);
    z.height = gtk_widget_get_height(widget);

    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::ZOOM) || !p->isFree()) {
        return true;
    }
    const auto stillHere = queue.aliveToken();
    const AreaCallResult res = p->call(AreaHandler::ZOOM, z, nullptr, host.look());
    if (!stillHere) {
        reportIfAreaDied(p, res);
        return false;
    }
    queue.noteCallResult(AreaHandler::ZOOM, p, res, dragging);
    return true;
}

bool AreaZoom::beginPinch(double cx, double cy, double initialScale) {
    // A second finger cancels an ongoing drag before starting zoom
    if (hooks.cancelActiveDrag) {
        hooks.cancelActiveDrag();
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::ZOOM)) {
        return false;
    }
    zoomActive = true;
    lastZoomScale = initialScale > 0.0 && std::isfinite(initialScale) ? initialScale : 1.0;
    lastZoomCenter = {cx, cy};
    return true;
}

void AreaZoom::updatePinch(double scale, double cx, double cy, std::optional<xoj::util::Point<double>> explicitDelta) {
    if (!zoomActive) {
        return;
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::ZOOM)) {
        return;
    }
    const double dx = explicitDelta ? explicitDelta->x : (cx - lastZoomCenter.x);
    const double dy = explicitDelta ? explicitDelta->y : (cy - lastZoomCenter.y);
    applyZoomDelta(scale, cx, cy, dx, dy);
}

void AreaZoom::endPinch() { zoomActive = false; }

bool AreaZoom::handleWheel(double dy, bool ctrl, double x, double y, bool surfaceUnits) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::ZOOM)) {
        return false;
    }
    // Plain wheel and two-finger scroll always go to the panel's GtkScrolledWindow
    if (!ctrl) {
        return false;
    }
    if (!std::isfinite(dy) || dy == 0.0) {
        return true;
    }
    const double steps = surfaceUnits ? dy / SURFACE_SCROLL_STEP_PX : dy;
    const double factor = std::clamp(std::pow(WHEEL_ZOOM_BASE, -steps), MIN_ZOOM_FACTOR, MAX_ZOOM_FACTOR);
    if (pendingZoom) {
        pendingZoom->factor = std::clamp(pendingZoom->factor * factor, MIN_ZOOM_FACTOR, MAX_ZOOM_FACTOR);
        pendingZoom->x = x;
        pendingZoom->y = y;
    } else {
        AreaEvent e;
        e.x = x;
        e.y = y;
        e.width = gtk_widget_get_width(widget);
        e.height = gtk_widget_get_height(widget);
        e.factor = factor;
        pendingZoom = e;
    }
    queue.requestFrame();
    return true;
}

void AreaZoom::ensureZoomController(bool need) {
    if (need && !zoom) {
        zoom = gtk_gesture_zoom_new();
        g_signal_connect(zoom, "begin", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             static_cast<AreaZoom*>(d)->onZoomBegin(g);
                         }),
                         this);
        g_signal_connect(zoom, "scale-changed", G_CALLBACK(+[](GtkGestureZoom* g, gdouble scale, gpointer d) {
                             static_cast<AreaZoom*>(d)->onZoomChange(g, scale);
                         }),
                         this);
        g_signal_connect(zoom, "update", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             auto* z = GTK_GESTURE_ZOOM(g);
                             static_cast<AreaZoom*>(d)->onZoomChange(z, gtk_gesture_zoom_get_scale_delta(z));
                         }),
                         this);
        g_signal_connect(zoom, "end", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             static_cast<AreaZoom*>(d)->onZoomEnd(g);
                         }),
                         this);
        g_signal_connect(zoom, "cancel", G_CALLBACK(+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                             static_cast<AreaZoom*>(d)->endPinch();
                         }),
                         this);
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(zoom));
        if (hooks.onZoomAttached) {
            hooks.onZoomAttached(zoom);
        }
    } else if (!need && zoom) {
        g_signal_handlers_disconnect_by_data(zoom, this);
        gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(zoom));
        zoom = nullptr;
    }
}

void AreaZoom::ensureScrollController(bool need) {
    if (need && !scroll) {
        scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
        g_signal_connect(scroll, "scroll",
                         G_CALLBACK(+[](GtkEventControllerScroll* s, gdouble dx, gdouble dy, gpointer d) -> gboolean {
                             return static_cast<AreaZoom*>(d)->onScroll(s, dx, dy);
                         }),
                         this);
        gtk_widget_add_controller(widget, scroll);
    } else if (!need && scroll) {
        g_signal_handlers_disconnect_by_data(scroll, this);
        gtk_widget_remove_controller(widget, scroll);
        scroll = nullptr;
    }
}

void AreaZoom::applyZoomDelta(double scale, double cx, double cy, double dx, double dy) {
    const double factor = (lastZoomScale > 0.0 && scale > 0.0 && std::isfinite(scale)) ? (scale / lastZoomScale) : 1.0;
    lastZoomScale = scale > 0.0 && std::isfinite(scale) ? scale : lastZoomScale;
    lastZoomCenter = {cx, cy};
    if (factor == 1.0 && dx == 0.0 && dy == 0.0) {
        return;
    }
    if (pendingZoom) {
        pendingZoom->factor = std::clamp(pendingZoom->factor * factor, MIN_ZOOM_FACTOR, MAX_ZOOM_FACTOR);
        pendingZoom->dx += dx;
        pendingZoom->dy += dy;
        pendingZoom->x = cx;
        pendingZoom->y = cy;
    } else {
        AreaEvent e;
        e.x = cx;
        e.y = cy;
        e.width = gtk_widget_get_width(widget);
        e.height = gtk_widget_get_height(widget);
        e.factor = std::clamp(factor, MIN_ZOOM_FACTOR, MAX_ZOOM_FACTOR);
        e.dx = dx;
        e.dy = dy;
        pendingZoom = e;
    }
    queue.requestFrame();
}

gboolean AreaZoom::onScroll(GtkEventControllerScroll* ctrl, gdouble, gdouble dy) {
    const auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(ctrl)) &
                       gtk_accelerator_get_default_mod_mask();
    const bool ctrlOnly = (state & GDK_CONTROL_MASK) != 0 && (state & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == 0;
    const auto fallback = hooks.fallbackPosition ? hooks.fallbackPosition() : std::nullopt;
    const auto pos =
            areaEventPosition(widget, gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(ctrl)), fallback);
    const bool surfaceUnits = gtk_event_controller_scroll_get_unit(ctrl) == GDK_SCROLL_UNIT_SURFACE;
    return handleWheel(dy, ctrlOnly, pos.x, pos.y, surfaceUnits) ? GDK_EVENT_STOP : GDK_EVENT_PROPAGATE;
}

void AreaZoom::onZoomBegin(GtkGesture* gesture) {
    if (!gtk_gesture_is_active(gesture)) {
        return;
    }
    double cx = 0;
    double cy = 0;
    if (!gtk_gesture_get_bounding_box_center(gesture, &cx, &cy)) {
        const auto fallback = hooks.fallbackPosition ? hooks.fallbackPosition() : std::nullopt;
        const auto pos = areaEventPosition(
                widget, gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture)), fallback);
        cx = pos.x;
        cy = pos.y;
    }
    const double initialScale = gtk_gesture_zoom_get_scale_delta(GTK_GESTURE_ZOOM(gesture));
    const bool claimed = beginPinch(cx, cy, initialScale);
    gtk_gesture_set_state(gesture, claimed ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

void AreaZoom::onZoomChange(GtkGestureZoom* gesture, gdouble scale) {
    double cx = lastZoomCenter.x;
    double cy = lastZoomCenter.y;
    std::optional<xoj::util::Point<double>> explicitDelta;
    if (!gtk_gesture_get_bounding_box_center(GTK_GESTURE(gesture), &cx, &cy)) {
        if (GdkEvent* ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture))) {
            const auto fallback = hooks.fallbackPosition ? hooks.fallbackPosition() : std::nullopt;
            const auto pos = areaEventPosition(widget, ev, fallback);
            cx = pos.x;
            cy = pos.y;
            if (gdk_event_get_event_type(ev) == GDK_TOUCHPAD_PINCH) {
                double dx = 0;
                double dy = 0;
                gdk_touchpad_event_get_deltas(ev, &dx, &dy);
                explicitDelta = xoj::util::Point<double>{dx, dy};
            } else {
                explicitDelta = xoj::util::Point<double>{0.0, 0.0};
            }
        }
    }
    updatePinch(scale, cx, cy, explicitDelta);
}

void AreaZoom::onZoomEnd(GtkGesture* gesture) {
    if (!gtk_gesture_is_active(gesture)) {
        endPinch();
    }
}

}  // namespace xoj::blocks
