/*
 * Xournal++
 *
 * Pointer, pen, touch, hover and zoom input for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaInput.h"

#include <algorithm>  // for clamp, erase_if, find_if, max
#include <cmath>      // for isfinite, pow
#include <utility>    // for move, pair

#include "model/Drawing.h"

namespace xoj::blocks {
namespace {

/// After BlockView::scheduleUpdate (G_PRIORITY_HIGH_IDLE = 100) and before GDK_PRIORITY_REDRAW (120)
constexpr gint QUEUE_PRIORITY = G_PRIORITY_HIGH_IDLE + 10;
constexpr double WHEEL_ZOOM_BASE = 1.25;
constexpr double SURFACE_SCROLL_STEP_PX = 48.0;
constexpr double MIN_ZOOM_FACTOR = 0.05;
constexpr double MAX_ZOOM_FACTOR = 20.0;

constexpr std::pair<GdkInputSource, AreaDevice> SOURCE_DEVICES[] = {
        {GDK_SOURCE_PEN, AreaDevice::PEN},
        {GDK_SOURCE_TOUCHSCREEN, AreaDevice::TOUCH},
};

bool isTouchEventType(GdkEventType type) {
    return type == GDK_TOUCH_BEGIN || type == GDK_TOUCH_UPDATE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL;
}

AreaDevice deviceOf(GdkEvent* ev, GdkDevice* dev, AreaDevice fallback = AreaDevice::MOUSE) {
    if (ev) {
        if (isTouchEventType(gdk_event_get_event_type(ev))) {
            return AreaDevice::TOUCH;
        }
        if (GdkDeviceTool* tool = gdk_event_get_device_tool(ev)) {
            return gdk_device_tool_get_tool_type(tool) == GDK_DEVICE_TOOL_TYPE_ERASER ? AreaDevice::ERASER :
                                                                                        AreaDevice::PEN;
        }
        if (!dev) {
            dev = gdk_event_get_device(ev);
        }
    }
    if (!dev) {
        return fallback;
    }
    if (GdkDeviceTool* tool = gdk_device_get_device_tool(dev)) {
        return gdk_device_tool_get_tool_type(tool) == GDK_DEVICE_TOOL_TYPE_ERASER ? AreaDevice::ERASER :
                                                                                    AreaDevice::PEN;
    }
    const GdkInputSource source = gdk_device_get_source(dev);
    const auto* found = std::find_if(std::begin(SOURCE_DEVICES), std::end(SOURCE_DEVICES),
                                     [source](const auto& entry) { return entry.first == source; });
    return found != std::end(SOURCE_DEVICES) ? found->second : AreaDevice::MOUSE;
}

double forceOf(GdkEvent* ev, AreaDevice device) {
    if (device == AreaDevice::TOUCH || !ev) {
        return 1.0;
    }
    double pressure = 1.0;
    if (gdk_event_get_axis(ev, GDK_AXIS_PRESSURE, &pressure) && std::isfinite(pressure)) {
        return std::clamp(pressure, 0.0, 1.0);
    }
    return 1.0;
}

void fillModifiers(AreaEvent& e, GtkEventController* ctrl) {
    const auto state = gtk_event_controller_get_current_event_state(ctrl);
    e.shift = (state & GDK_SHIFT_MASK) != 0;
    e.control = (state & GDK_CONTROL_MASK) != 0;
    e.alt = (state & GDK_ALT_MASK) != 0;
}

/// Runs cancel(g) when the plugin is free; captures no widget pointers so it works after the block is removed
void runCancelWhenFree(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                       AreaLook look) {
    if (!painter || !painter->has(AreaHandler::CANCEL)) {
        return;
    }
    if (!painter->isFree()) {
        painter->whenFree([painter, dragData = std::move(dragData), look]() mutable {
            runCancelWhenFree(std::move(painter), std::move(dragData), look);
        });
        return;
    }
    const AreaCallResult res = painter->call(AreaHandler::CANCEL, {}, dragData, look);
    if (!res.ok && !res.error.empty()) {
        painter->reportError(res.error);
    }
}

}  // namespace

AreaInput::AreaInput(GtkWidget* widget, AreaInputHost host): widget(widget), host(std::move(host)) {}

AreaInput::~AreaInput() {
    cancelDrag(false);
    drainUnfinishedDrags();
    detachDragGuards();
    if (frameTick) {
        gtk_widget_remove_tick_callback(widget, frameTick);
        frameTick = 0;
    }
    queueSource.cancel();
    ensureDragControllers(false);
    ensureMotionController(false);
    ensureScrollController(false);
    ensureZoomController(false);
}

void AreaInput::sync() {
    const auto p = host.painter();
    const bool wantPress = p && p->has(AreaHandler::PRESS);
    const bool wantHover = p && p->has(AreaHandler::HOVER);
    const bool wantZoom = p && p->has(AreaHandler::ZOOM);

    if (dragging && !wantPress) {
        // The new content dropped press while a drag was live: end it cleanly with the old painter's cancel
        cancelDrag(true, dragPainter);
    }
    if (!wantHover && !dragging) {
        pendingHover.reset();
        host.clearOverlay();
    }
    if (!wantZoom) {
        zoomActive = false;
        pendingZoom.reset();
    }

    ensureDragControllers(wantPress);
    ensureZoomController(wantPress || wantZoom);
    ensureMotionController(wantHover);
    ensureScrollController(wantZoom);
}

void AreaInput::unmapped() {
    if (frameTick) {
        gtk_widget_remove_tick_callback(widget, frameTick);
        frameTick = 0;
    }
    pointerInside = false;
    zoomActive = false;
    pendingHover.reset();
    pendingZoom.reset();
    cancelDrag(true);
    host.clearOverlay();
}

void AreaInput::afterDraw(bool fromHover) {
    if (!fromHover && pointerInside && !dragging) {
        scheduleRehover();
    }
}

void AreaInput::cancelActiveDrag() { cancelDrag(true); }

void AreaInput::simulatePinchBegin(double cx, double cy) { beginPinch(cx, cy); }

void AreaInput::simulatePinchChange(double scale, double cx, double cy) { updatePinch(scale, cx, cy); }

void AreaInput::simulatePinchEnd() { endPinch(); }

bool AreaInput::simulateWheel(double dy, bool ctrl, double x, double y) { return handleWheel(dy, ctrl, x, y, false); }

void AreaInput::ensureDragControllers(bool need) {
    if (need && !click) {
        click = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
        drag = gtk_gesture_drag_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);

        g_signal_connect(click, "pressed",
                         G_CALLBACK(+[](GtkGestureClick* g, gint nPress, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaInput*>(d)->onPressed(g, nPress, x, y);
                         }),
                         this);
        g_signal_connect(click, "released", G_CALLBACK(+[](GtkGestureClick* g, gint, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaInput*>(d)->onReleased(GTK_EVENT_CONTROLLER(g), x, y);
                         }),
                         this);
        g_signal_connect(click, "cancel", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence* seq, gpointer d) {
                             static_cast<AreaInput*>(d)->onGestureCancel(g, seq);
                         }),
                         this);
        g_signal_connect(drag, "drag-update", G_CALLBACK(+[](GtkGestureDrag* g, gdouble ox, gdouble oy, gpointer d) {
                             static_cast<AreaInput*>(d)->onDragUpdate(g, ox, oy);
                         }),
                         this);
        g_signal_connect(drag, "drag-end", G_CALLBACK(+[](GtkGestureDrag* g, gdouble ox, gdouble oy, gpointer d) {
                             static_cast<AreaInput*>(d)->onDragEnd(g, ox, oy);
                         }),
                         this);
        g_signal_connect(drag, "cancel", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence* seq, gpointer d) {
                             static_cast<AreaInput*>(d)->onGestureCancel(g, seq);
                         }),
                         this);

        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(click));
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));
        gtk_gesture_group(click, drag);
        if (zoom) {
            gtk_gesture_group(click, zoom);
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

void AreaInput::ensureZoomController(bool need) {
    if (need && !zoom) {
        zoom = gtk_gesture_zoom_new();
        g_signal_connect(zoom, "begin", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             static_cast<AreaInput*>(d)->onZoomBegin(g);
                         }),
                         this);
        g_signal_connect(zoom, "scale-changed", G_CALLBACK(+[](GtkGestureZoom* g, gdouble scale, gpointer d) {
                             static_cast<AreaInput*>(d)->onZoomChange(g, scale);
                         }),
                         this);
        g_signal_connect(zoom, "update", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             auto* z = GTK_GESTURE_ZOOM(g);
                             static_cast<AreaInput*>(d)->onZoomChange(z, gtk_gesture_zoom_get_scale_delta(z));
                         }),
                         this);
        g_signal_connect(zoom, "end", G_CALLBACK(+[](GtkGesture* g, GdkEventSequence*, gpointer d) {
                             static_cast<AreaInput*>(d)->onZoomEnd(g);
                         }),
                         this);
        g_signal_connect(zoom, "cancel", G_CALLBACK(+[](GtkGesture*, GdkEventSequence*, gpointer d) {
                             static_cast<AreaInput*>(d)->endPinch();
                         }),
                         this);
        gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(zoom));
        if (click) {
            gtk_gesture_group(click, zoom);
        }
    } else if (!need && zoom) {
        g_signal_handlers_disconnect_by_data(zoom, this);
        gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(zoom));
        zoom = nullptr;
    }
}

void AreaInput::ensureMotionController(bool need) {
    if (need && !motion) {
        motion = gtk_event_controller_motion_new();
        g_signal_connect(motion, "enter",
                         G_CALLBACK(+[](GtkEventControllerMotion* m, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaInput*>(d)->onEnterOrMotion(m, x, y);
                         }),
                         this);
        g_signal_connect(motion, "motion",
                         G_CALLBACK(+[](GtkEventControllerMotion* m, gdouble x, gdouble y, gpointer d) {
                             static_cast<AreaInput*>(d)->onEnterOrMotion(m, x, y);
                         }),
                         this);
        g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, gpointer d) {
                             static_cast<AreaInput*>(d)->onLeave();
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

void AreaInput::ensureScrollController(bool need) {
    if (need && !scroll) {
        scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES);
        g_signal_connect(scroll, "scroll",
                         G_CALLBACK(+[](GtkEventControllerScroll* s, gdouble dx, gdouble dy, gpointer d) -> gboolean {
                             return static_cast<AreaInput*>(d)->onScroll(s, dx, dy);
                         }),
                         this);
        gtk_widget_add_controller(widget, scroll);
    } else if (!need && scroll) {
        g_signal_handlers_disconnect_by_data(scroll, this);
        gtk_widget_remove_controller(widget, scroll);
        scroll = nullptr;
    }
}

void AreaInput::attachDragGuards() {
    detachDragGuards();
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
                         auto* self = static_cast<AreaInput*>(d);
                         if (key == GDK_KEY_Escape && self->dragging) {
                             self->cancelDrag(true);
                             return GDK_EVENT_STOP;
                         }
                         return GDK_EVENT_PROPAGATE;
                     }),
                     this);
    gtk_widget_add_controller(dragRoot, escapeController);
    if (GTK_IS_WINDOW(dragRoot)) {
        activeSignal = g_signal_connect(dragRoot, "notify::is-active",
                                        G_CALLBACK(+[](GtkWindow* win, GParamSpec*, gpointer d) {
                                            auto* self = static_cast<AreaInput*>(d);
                                            if (self->dragging && !gtk_window_is_active(win)) {
                                                self->cancelDrag(true);
                                            }
                                        }),
                                        this);
    }
}

void AreaInput::detachDragGuards() {
    if (!dragRoot) {
        return;
    }
    if (activeSignal) {
        g_signal_handler_disconnect(dragRoot, activeSignal);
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

AreaEvent AreaInput::makePointerEvent(GtkEventController* ctrl, double x, double y, AreaDevice fallbackDevice) const {
    AreaEvent e;
    e.x = x;
    e.y = y;
    e.width = gtk_widget_get_width(widget);
    e.height = gtk_widget_get_height(widget);
    GdkEvent* ev = ctrl ? gtk_event_controller_get_current_event(ctrl) : nullptr;
    GdkDevice* dev = ctrl ? gtk_event_controller_get_current_event_device(ctrl) : nullptr;
    e.device = deviceOf(ev, dev, fallbackDevice);
    e.force = forceOf(ev, e.device);
    if (ctrl) {
        fillModifiers(e, ctrl);
    }
    return e;
}

xoj::util::Point<double> AreaInput::eventPosition(GdkEvent* ev) const {
    double sx = 0;
    double sy = 0;
    if (ev && gdk_event_get_position(ev, &sx, &sy)) {
        if (GtkNative* native = gtk_widget_get_native(widget)) {
            double tx = 0;
            double ty = 0;
            gtk_native_get_surface_transform(native, &tx, &ty);
            const graphene_point_t inNative =
                    GRAPHENE_POINT_INIT(static_cast<float>(sx - tx), static_cast<float>(sy - ty));
            graphene_point_t inWidget{};
            if (gtk_widget_compute_point(GTK_WIDGET(native), widget, &inNative, &inWidget)) {
                return {inWidget.x, inWidget.y};
            }
        }
    }
    if (pointerInside) {
        return lastPointer;
    }
    return {gtk_widget_get_width(widget) / 2.0, gtk_widget_get_height(widget) / 2.0};
}

void AreaInput::onPressed(GtkGestureClick* gesture, gint nPress, gdouble x, gdouble y) {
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

    AreaEvent e = makePointerEvent(GTK_EVENT_CONTROLLER(gesture), x, y, AreaDevice::MOUSE);
    e.startX = x;
    e.startY = y;
    e.clicks = std::max(1, static_cast<int>(nPress));

    dragging = true;
    liveDragId = ++nextDragId;
    dragStart = {x, y};
    dragClicks = e.clicks;
    dragDevice = e.device;
    dragSequence = gtk_gesture_single_get_current_sequence(GTK_GESTURE_SINGLE(gesture));
    dragPainter = p;
    lastPointer = {x, y};
    if (e.device != AreaDevice::TOUCH) {
        lastPointerDevice = e.device;
    }
    pendingMove.reset();
    pendingHover.reset();
    attachDragGuards();
    host.clearOverlay();

    queue.push_back({AreaHandler::PRESS, liveDragId, e, nullptr});
    scheduleQueue();
}

void AreaInput::onDragUpdate(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY) {
    if (!dragging) {
        return;
    }
    const double x = dragStart.x + offsetX;
    const double y = dragStart.y + offsetY;
    lastPointer = {x, y};
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::MOVE)) {
        return;
    }
    AreaEvent e = makePointerEvent(GTK_EVENT_CONTROLLER(gesture), x, y, dragDevice);
    e.startX = dragStart.x;
    e.startY = dragStart.y;
    e.clicks = dragClicks;
    if (!queue.empty() && queue.back().handler == AreaHandler::MOVE && queue.back().dragId == liveDragId) {
        queue.back().event = e;
        return;
    }
    pendingMove = PendingMove{liveDragId, e};
    requestFrame();
}

void AreaInput::onDragEnd(GtkGestureDrag* gesture, gdouble offsetX, gdouble offsetY) {
    if (!dragging) {
        return;
    }
    GdkEvent* ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture));
    const GdkEventType type = ev ? gdk_event_get_event_type(ev) : GDK_EVENT_LAST;
    if (!ev || type == GDK_GRAB_BROKEN || type == GDK_TOUCH_CANCEL) {
        cancelDrag(false);
        return;
    }
    onReleased(GTK_EVENT_CONTROLLER(gesture), dragStart.x + offsetX, dragStart.y + offsetY);
}

void AreaInput::onReleased(GtkEventController* ctrl, double x, double y) {
    if (!dragging) {
        return;
    }
    dragging = false;
    detachDragGuards();
    const uint64_t id = liveDragId;
    const AreaDevice device = dragDevice;
    const int clicks = dragClicks;
    const auto start = dragStart;
    dragSequence = nullptr;
    dragPainter.reset();
    lastPointer = {x, y};

    // Never lose the final move before release (plugins with press+move and no release rely on it)
    if (pendingMove && pendingMove->dragId == id) {
        enqueueMove(id, pendingMove->event);
        pendingMove.reset();
    }
    AreaEvent e = makePointerEvent(ctrl, x, y, device);
    e.startX = start.x;
    e.startY = start.y;
    e.clicks = clicks;
    queue.push_back({AreaHandler::RELEASE, id, e, nullptr});
    scheduleQueue();
}

void AreaInput::onGestureCancel(GtkGesture*, GdkEventSequence* seq) {
    if (dragging && seq == dragSequence) {
        cancelDrag(false);
    }
}

void AreaInput::cancelDrag(bool resetControllers, std::shared_ptr<const AreaPainter> overridePainter) {
    if (!dragging) {
        return;
    }
    dragging = false;
    detachDragGuards();
    const uint64_t id = liveDragId;
    dragSequence = nullptr;
    auto fallback = std::move(dragPainter);
    pendingMove.reset();
    host.clearOverlay();

    if (resetControllers) {
        if (drag) {
            gtk_event_controller_reset(GTK_EVENT_CONTROLLER(drag));
        }
        if (click) {
            gtk_event_controller_reset(GTK_EVENT_CONTROLLER(click));
        }
    }

    // If press itself has not run yet, drop it cleanly: cancel(g) is only for a drag whose press ran
    const size_t removedPress =
            std::erase_if(queue, [id](const Queued& q) { return q.dragId == id && q.handler == AreaHandler::PRESS; });
    std::erase_if(queue, [id](const Queued& q) { return q.dragId == id; });
    if (removedPress > 0 || failedDrags.erase(id) > 0) {
        flushPendingError(host.painter());
        return;
    }

    if (!dragTables.contains(id)) {
        flushPendingError(host.painter());
        return;
    }

    auto p = overridePainter ? std::move(overridePainter) : host.painter();
    if (!p) {
        p = std::move(fallback);
    }
    queue.push_back({AreaHandler::CANCEL, id, {}, std::move(p)});
    scheduleQueue();
}

void AreaInput::drainUnfinishedDrags() {
    const AreaLook look = host.look();
    const auto currentPainter = host.painter();
    std::unordered_map<uint64_t, std::shared_ptr<const AreaPainter>> cancelPainters;
    for (const auto& item: queue) {
        if (item.cancelPainter) {
            cancelPainters[item.dragId] = item.cancelPainter;
        }
    }
    queue.clear();
    for (auto& [id, dragData]: dragTables) {
        auto it = cancelPainters.find(id);
        auto p = (it != cancelPainters.end() && it->second) ? it->second : currentPainter;
        if (p) {
            queueCancelStandalone(std::move(p), std::move(dragData), look);
        }
    }
    dragTables.clear();
    failedDrags.clear();
    pendingMove.reset();
}

void AreaInput::queueCancelStandalone(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                                      AreaLook look) {
    struct CancelTask {
        std::shared_ptr<const AreaPainter> painter;
        std::shared_ptr<const void> dragData;
        AreaLook look;
        xoj::util::AliveToken token;
        AreaInput* input;
    };
    auto* task = new CancelTask{std::move(painter), std::move(dragData), std::move(look), alive.token(), this};
    g_idle_add_full(
            QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                auto* t = static_cast<CancelTask*>(d);
                if (t->token) {
                    t->input->flushPendingError(t->painter);
                }
                runCancelWhenFree(std::move(t->painter), std::move(t->dragData), t->look);
                return G_SOURCE_REMOVE;
            },
            task, +[](gpointer d) { delete static_cast<CancelTask*>(d); });
}

void AreaInput::onEnterOrMotion(GtkEventControllerMotion* ctrl, double x, double y) {
    auto* base = GTK_EVENT_CONTROLLER(ctrl);
    GdkEvent* ev = gtk_event_controller_get_current_event(base);
    GdkDevice* dev = gtk_event_controller_get_current_event_device(base);
    const AreaDevice device = deviceOf(ev, dev, AreaDevice::MOUSE);
    if (device == AreaDevice::TOUCH) {
        return;
    }
    pointerInside = true;
    lastPointer = {x, y};
    lastPointerDevice = device;
    lastHoverEvent = makePointerEvent(base, x, y, device);
    if (dragging) {
        return;
    }
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::HOVER)) {
        return;
    }
    pendingHover = lastHoverEvent;
    requestFrame();
}

void AreaInput::onLeave() {
    pointerInside = false;
    pendingHover.reset();
    if (!dragging) {
        host.clearOverlay();
    }
}

bool AreaInput::handleWheel(double dy, bool ctrl, double x, double y, bool surfaceUnits) {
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
    requestFrame();
    return true;
}

gboolean AreaInput::onScroll(GtkEventControllerScroll* ctrl, gdouble, gdouble dy) {
    const auto state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(ctrl)) &
                       gtk_accelerator_get_default_mod_mask();
    const bool ctrlOnly = (state & GDK_CONTROL_MASK) != 0 && (state & ~(GDK_CONTROL_MASK | GDK_SHIFT_MASK)) == 0;
    const auto pos = eventPosition(gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(ctrl)));
    const bool surfaceUnits = gtk_event_controller_scroll_get_unit(ctrl) == GDK_SCROLL_UNIT_SURFACE;
    return handleWheel(dy, ctrlOnly, pos.x, pos.y, surfaceUnits) ? GDK_EVENT_STOP : GDK_EVENT_PROPAGATE;
}

bool AreaInput::beginPinch(double cx, double cy, double initialScale) {
    // A second finger cancels an ongoing drag before starting zoom
    if (dragging) {
        cancelDrag(false);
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

void AreaInput::updatePinch(double scale, double cx, double cy, std::optional<xoj::util::Point<double>> explicitDelta) {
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

void AreaInput::endPinch() { zoomActive = false; }

void AreaInput::onZoomBegin(GtkGesture* gesture) {
    if (!gtk_gesture_is_active(gesture)) {
        return;
    }
    double cx = 0;
    double cy = 0;
    if (!gtk_gesture_get_bounding_box_center(gesture, &cx, &cy)) {
        const auto pos = eventPosition(gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture)));
        cx = pos.x;
        cy = pos.y;
    }
    const double initialScale = gtk_gesture_zoom_get_scale_delta(GTK_GESTURE_ZOOM(gesture));
    const bool claimed = beginPinch(cx, cy, initialScale);
    gtk_gesture_set_state(gesture, claimed ? GTK_EVENT_SEQUENCE_CLAIMED : GTK_EVENT_SEQUENCE_DENIED);
}

void AreaInput::applyZoomDelta(double scale, double cx, double cy, double dx, double dy) {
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
    requestFrame();
}

void AreaInput::onZoomChange(GtkGestureZoom* gesture, gdouble scale) {
    double cx = lastZoomCenter.x;
    double cy = lastZoomCenter.y;
    std::optional<xoj::util::Point<double>> explicitDelta;
    if (!gtk_gesture_get_bounding_box_center(GTK_GESTURE(gesture), &cx, &cy)) {
        if (GdkEvent* ev = gtk_event_controller_get_current_event(GTK_EVENT_CONTROLLER(gesture))) {
            const auto pos = eventPosition(ev);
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

void AreaInput::onZoomEnd(GtkGesture* gesture) {
    if (!gtk_gesture_is_active(gesture)) {
        endPinch();
    }
}

void AreaInput::enqueueMove(uint64_t dragId, const AreaEvent& event) {
    if (!queue.empty() && queue.back().handler == AreaHandler::MOVE && queue.back().dragId == dragId) {
        queue.back().event = event;
        return;
    }
    queue.push_back({AreaHandler::MOVE, dragId, event, nullptr});
}

void AreaInput::scheduleQueue() {
    if (queueSource || queue.empty()) {
        return;
    }
    queueSource = g_idle_add_full(
            QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                auto* self = static_cast<AreaInput*>(d);
                self->queueSource.consume();
                self->runNextQueued();
                return G_SOURCE_REMOVE;
            },
            this, nullptr);
}

void AreaInput::dispatchQueued(const Queued& item) {
    if (item.handler == AreaHandler::PRESS) {
        dispatchPress(item.dragId, item.event);
    } else if (item.handler == AreaHandler::MOVE) {
        dispatchMove(item.dragId, item.event);
    } else if (item.handler == AreaHandler::RELEASE) {
        dispatchRelease(item.dragId, item.event);
    } else if (item.handler == AreaHandler::CANCEL) {
        dispatchCancel(item.dragId, item.cancelPainter);
    }
}

void AreaInput::runNextQueued() {
    if (queue.empty()) {
        if (pendingMove || pendingHover || pendingZoom) {
            requestFrame();
        }
        return;
    }

    const auto peekPainter = [this](const Queued& item) {
        return item.cancelPainter ? item.cancelPainter : host.painter();
    };

    const Queued& head = queue.front();
    const auto headPainter = peekPainter(head);
    if (!headPainter) {
        queue.pop_front();
        if (!queue.empty()) {
            scheduleQueue();
        }
        return;
    }

    // If the app was locked during an active drag, replace its remaining move/release with one cancel at the head
    if (headPainter->isBlocked() && (head.handler == AreaHandler::MOVE || head.handler == AreaHandler::RELEASE) &&
        dragTables.contains(head.dragId)) {
        const uint64_t blockedId = head.dragId;
        if (dragging && liveDragId == blockedId) {
            dragging = false;
            detachDragGuards();
            dragSequence = nullptr;
            dragPainter.reset();
            pendingMove.reset();
            if (drag) {
                gtk_event_controller_reset(GTK_EVENT_CONTROLLER(drag));
            }
            if (click) {
                gtk_event_controller_reset(GTK_EVENT_CONTROLLER(click));
            }
        }
        host.clearOverlay();
        std::erase_if(queue, [blockedId](const Queued& q) {
            return q.dragId == blockedId && (q.handler == AreaHandler::MOVE || q.handler == AreaHandler::RELEASE);
        });
        queue.push_front({AreaHandler::CANCEL, blockedId, {}, nullptr});
    }

    const Queued& current = queue.front();
    const auto p = peekPainter(current);
    if (!p) {
        queue.pop_front();
        if (!queue.empty()) {
            scheduleQueue();
        }
        return;
    }

    // Peek without popping while busy so later events stay strictly behind the head
    if (!p->isFree()) {
        if (!waitingForFree) {
            waitingForFree = true;
            if (!p->whenFree(alive.bind([this]() {
                    waitingForFree = false;
                    scheduleQueue();
                }))) {
                waitingForFree = false;
                queue.clear();
                dragTables.clear();
                failedDrags.clear();
                pendingMove.reset();
                pendingHover.reset();
                pendingZoom.reset();
                flushPendingError(p);
            }
        }
        return;
    }

    waitingForFree = false;
    const Queued next = queue.front();
    queue.pop_front();

    const auto stillHere = alive.token();
    dispatchQueued(next);
    if (!stillHere) {
        return;
    }
    // One discrete event per turn so BlockView::update (priority 100) runs between setContent and the next event
    if (!queue.empty()) {
        scheduleQueue();
    } else if (pendingMove || pendingHover || pendingZoom) {
        requestFrame();
    }
}

void AreaInput::requestFrame() {
    if (!frameTick && gtk_widget_get_mapped(widget)) {
        frameTick = gtk_widget_add_tick_callback(
                widget,
                +[](GtkWidget*, GdkFrameClock*, gpointer d) -> gboolean {
                    auto* self = static_cast<AreaInput*>(d);
                    self->frameTick = 0;
                    self->onFrame();
                    return G_SOURCE_REMOVE;
                },
                this, nullptr);
    }
}

void AreaInput::onFrame() {
    if (!queue.empty()) {
        // Keep queued events ahead of frame-bundled work without spinning frames while waiting
        if (!waitingForFree) {
            scheduleQueue();
        }
        return;
    }
    const auto stillHere = alive.token();
    if (pendingMove) {
        const PendingMove m = *pendingMove;
        pendingMove.reset();
        const auto p = host.painter();
        if (p && !p->isFree()) {
            enqueueMove(m.dragId, m.event);
            scheduleQueue();
            return;
        }
        dispatchMove(m.dragId, m.event);
        if (!stillHere) {
            return;
        }
    }
    if (pendingZoom) {
        AreaEvent z = *pendingZoom;
        pendingZoom.reset();
        z.width = gtk_widget_get_width(widget);
        z.height = gtk_widget_get_height(widget);
        dispatchZoom(z);
        if (!stillHere) {
            return;
        }
    }
    if (pendingHover && !dragging) {
        AreaEvent h = *pendingHover;
        pendingHover.reset();
        h.width = gtk_widget_get_width(widget);
        h.height = gtk_widget_get_height(widget);
        dispatchHover(h);
        if (!stillHere) {
            return;
        }
    }
}

void AreaInput::dispatchPress(uint64_t dragId, const AreaEvent& event) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::PRESS)) {
        failedDrags.insert(dragId);
        return;
    }
    const auto stillHere = alive.token();
    auto dragData = p->makeDrag();
    if (!stillHere) {
        return;
    }
    dragTables[dragId] = dragData;
    const AreaCallResult res = p->call(AreaHandler::PRESS, event, dragData, host.look());
    if (!stillHere) {
        return;
    }
    noteCallResult(p, res, dragging);
    if (!res.ok || !res.ran) {
        dragTables.erase(dragId);
        failedDrags.insert(dragId);
        host.clearOverlay();
        return;
    }
    if (res.overlay) {
        host.setOverlay(*res.overlay);
    }
}

void AreaInput::dispatchMove(uint64_t dragId, const AreaEvent& event) {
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
    const auto stillHere = alive.token();
    const auto dragData = tableIt->second;
    const AreaCallResult res = p->call(AreaHandler::MOVE, event, dragData, host.look());
    if (!stillHere) {
        return;
    }
    noteCallResult(p, res, dragging);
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

void AreaInput::dispatchRelease(uint64_t dragId, const AreaEvent& event) {
    host.clearOverlay();
    const bool failed = failedDrags.erase(dragId) > 0;
    bool hadDrag = false;
    std::shared_ptr<const void> dragData;
    if (auto it = dragTables.find(dragId); it != dragTables.end()) {
        hadDrag = true;
        dragData = std::move(it->second);
        dragTables.erase(it);
    }
    const auto p = host.painter();
    if (failed || !hadDrag || !p) {
        flushPendingError(p);
        if (!dragging && pointerInside) {
            scheduleRehover();
        }
        return;
    }
    const auto stillHere = alive.token();
    if (p->has(AreaHandler::RELEASE)) {
        const AreaCallResult res = p->call(AreaHandler::RELEASE, event, dragData, host.look());
        if (!stillHere) {
            return;
        }
        noteCallResult(p, res, false);
    }
    flushPendingError(p);
    if (!dragging && pointerInside) {
        scheduleRehover();
    }
}

void AreaInput::dispatchCancel(uint64_t dragId, const std::shared_ptr<const AreaPainter>& overridePainter) {
    host.clearOverlay();
    failedDrags.erase(dragId);
    auto tableIt = dragTables.find(dragId);
    const auto p = overridePainter ? overridePainter : host.painter();
    if (tableIt == dragTables.end() || !p) {
        if (tableIt != dragTables.end()) {
            dragTables.erase(tableIt);
        }
        flushPendingError(p);
        if (!dragging && pointerInside) {
            scheduleRehover();
        }
        return;
    }
    auto dragData = std::move(tableIt->second);
    dragTables.erase(tableIt);

    const auto stillHere = alive.token();
    if (p->has(AreaHandler::CANCEL)) {
        const AreaCallResult res = p->call(AreaHandler::CANCEL, {}, dragData, host.look());
        if (!stillHere) {
            return;
        }
        noteCallResult(p, res, false);
    }
    flushPendingError(p);
    if (!dragging && pointerInside) {
        scheduleRehover();
    }
}

void AreaInput::dispatchHover(const AreaEvent& event) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::HOVER) || !p->isFree()) {
        return;
    }
    const auto stillHere = alive.token();
    const uint64_t serialBefore = host.redrawSerial();
    const AreaCallResult res = p->call(AreaHandler::HOVER, event, nullptr, host.look());
    if (!stillHere) {
        return;
    }
    if (host.redrawSerial() != serialBefore) {
        host.markHoverRedraw();
    }
    noteCallResult(p, res, false);
    if (res.ok && res.ran && res.overlay && !dragging && pointerInside) {
        host.setOverlay(*res.overlay);
    }
}

void AreaInput::dispatchZoom(const AreaEvent& event) {
    const auto p = host.painter();
    if (!p || !p->has(AreaHandler::ZOOM) || !p->isFree()) {
        return;
    }
    const auto stillHere = alive.token();
    const AreaCallResult res = p->call(AreaHandler::ZOOM, event, nullptr, host.look());
    if (!stillHere) {
        return;
    }
    noteCallResult(p, res, dragging);
}

void AreaInput::noteCallResult(const std::shared_ptr<const AreaPainter>& painter, const AreaCallResult& res,
                               bool pointerDown) {
    if (!res.ran) {
        return;
    }
    if (res.ok) {
        host.lastError().clear();
        return;
    }
    if (res.error.empty() || res.error == host.lastError()) {
        return;
    }
    host.lastError() = res.error;
    if (pointerDown) {
        pendingError = res.error;
    } else if (painter) {
        painter->reportError(res.error);
    }
}

void AreaInput::flushPendingError(const std::shared_ptr<const AreaPainter>& painter) {
    if (!pendingError.empty() && painter) {
        std::string msg = std::move(pendingError);
        pendingError.clear();
        painter->reportError(msg);
    }
}

void AreaInput::scheduleRehover() {
    if (lastPointerDevice == AreaDevice::TOUCH) {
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
    requestFrame();
}

}  // namespace xoj::blocks
