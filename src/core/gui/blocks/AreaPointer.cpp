/*
 * Xournal++
 *
 * Shared GDK pointer translation helpers for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#include "AreaPointer.h"

#include <algorithm>  // for clamp, find_if
#include <cmath>      // for isfinite
#include <utility>    // for move, pair

namespace xoj::blocks {
namespace {

constexpr std::pair<GdkInputSource, AreaDevice> SOURCE_DEVICES[] = {
        {GDK_SOURCE_PEN, AreaDevice::PEN},
        {GDK_SOURCE_TOUCHSCREEN, AreaDevice::TOUCH},
};

bool isTouchEventType(GdkEventType type) {
    return type == GDK_TOUCH_BEGIN || type == GDK_TOUCH_UPDATE || type == GDK_TOUCH_END || type == GDK_TOUCH_CANCEL;
}

struct StandaloneCall {
    std::shared_ptr<const AreaPainter> painter;
    AreaHandler handler;
    AreaEvent event;
    std::shared_ptr<const void> dragData;
    AreaLook look;
    xoj::util::GSourceURef retry;
};

void runStandaloneWhenFree(std::shared_ptr<StandaloneCall> task) {
    if (!task->painter || !task->painter->isAlive() || !task->painter->has(task->handler)) {
        return;
    }
    if (!task->painter->isFree()) {
        waitUntilAreaFree(task->painter, task->retry, [task]() { runStandaloneWhenFree(task); });
        return;
    }
    const AreaCallResult res = task->painter->call(task->handler, task->event, task->dragData, task->look);
    if (!res.ok && !res.error.empty()) {
        task->painter->reportError(res.error);
    }
}

void scheduleStandalone(std::shared_ptr<const AreaPainter> painter, AreaHandler handler, AreaEvent event,
                        std::shared_ptr<const void> dragData, AreaLook look) {
    auto task = std::make_shared<StandaloneCall>();
    task->painter = std::move(painter);
    task->handler = handler;
    task->event = std::move(event);
    task->dragData = std::move(dragData);
    task->look = std::move(look);
    auto* holder = new std::shared_ptr<StandaloneCall>(std::move(task));
    g_idle_add_full(
            AREA_QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                runStandaloneWhenFree(*static_cast<std::shared_ptr<StandaloneCall>*>(d));
                return G_SOURCE_REMOVE;
            },
            holder, +[](gpointer d) { delete static_cast<std::shared_ptr<StandaloneCall>*>(d); });
}

}  // namespace

AreaDevice areaDeviceOf(GdkEvent* ev, GdkDevice* dev, AreaDevice fallback) {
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

double areaForceOf(GdkEvent* ev, AreaDevice device) {
    if (device == AreaDevice::TOUCH || !ev) {
        return 1.0;
    }
    double pressure = 1.0;
    if (gdk_event_get_axis(ev, GDK_AXIS_PRESSURE, &pressure) && std::isfinite(pressure)) {
        return std::clamp(pressure, 0.0, 1.0);
    }
    return 1.0;
}

void fillAreaModifiers(AreaEvent& e, GtkEventController* ctrl) {
    const auto state = gtk_event_controller_get_current_event_state(ctrl);
    e.shift = (state & GDK_SHIFT_MASK) != 0;
    e.control = (state & GDK_CONTROL_MASK) != 0;
    e.alt = (state & GDK_ALT_MASK) != 0;
}

bool isPointerButtonDown(GtkWidget* widget) {
    GtkNative* native = gtk_widget_get_native(widget);
    GdkSurface* surface = native ? gtk_native_get_surface(native) : nullptr;
    GdkSeat* seat = surface ? gdk_display_get_default_seat(gtk_widget_get_display(widget)) : nullptr;
    GdkDevice* pointer = seat ? gdk_seat_get_pointer(seat) : nullptr;
    GdkModifierType state{};
    if (!pointer || !gdk_surface_get_device_position(surface, pointer, nullptr, nullptr, &state)) {
        return false;
    }
    return (state & ANY_BUTTON) != 0;
}

AreaEvent makeAreaPointerEvent(GtkWidget* widget, GtkEventController* ctrl, double x, double y,
                               AreaDevice fallbackDevice) {
    AreaEvent e;
    e.x = x;
    e.y = y;
    e.width = gtk_widget_get_width(widget);
    e.height = gtk_widget_get_height(widget);
    GdkEvent* ev = ctrl ? gtk_event_controller_get_current_event(ctrl) : nullptr;
    GdkDevice* dev = ctrl ? gtk_event_controller_get_current_event_device(ctrl) : nullptr;
    e.device = areaDeviceOf(ev, dev, fallbackDevice);
    e.force = areaForceOf(ev, e.device);
    if (ctrl) {
        fillAreaModifiers(e, ctrl);
    }
    return e;
}

xoj::util::Point<double> areaEventPosition(GtkWidget* widget, GdkEvent* ev,
                                           std::optional<xoj::util::Point<double>> fallback) {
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
    if (fallback) {
        return *fallback;
    }
    return {gtk_widget_get_width(widget) / 2.0, gtk_widget_get_height(widget) / 2.0};
}

bool waitUntilAreaFree(const std::shared_ptr<const AreaPainter>& painter, xoj::util::GSourceURef& retrySource,
                       std::function<void()> wake) {
    if (!painter || !painter->isAlive()) {
        return false;
    }
    if (!painter->isFree() && painter->whenFree(wake)) {
        return true;
    }
    if (!retrySource) {
        struct Retry {
            xoj::util::GSourceURef* source;
            std::function<void()> wake;
        };
        auto* data = new Retry{&retrySource, std::move(wake)};
        const auto run = +[](gpointer d) -> gboolean {
            auto* r = static_cast<Retry*>(d);
            r->source->consume();
            auto fn = std::move(r->wake);
            fn();
            return G_SOURCE_REMOVE;
        };
        const auto destroy = +[](gpointer d) { delete static_cast<Retry*>(d); };
        retrySource = painter->isFree() ?
                              g_idle_add_full(AREA_QUEUE_PRIORITY, run, data, destroy) :
                              g_timeout_add_full(G_PRIORITY_DEFAULT, AREA_BUSY_RETRY_MS, run, data, destroy);
    }
    return true;
}

void scheduleStandaloneAreaCancel(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                                  AreaLook look) {
    scheduleStandalone(std::move(painter), AreaHandler::CANCEL, {}, std::move(dragData), std::move(look));
}

void scheduleStandaloneAreaKeyUp(std::shared_ptr<const AreaPainter> painter, AreaEvent event, AreaLook look) {
    scheduleStandalone(std::move(painter), AreaHandler::KEY_UP, std::move(event), nullptr, std::move(look));
}

}  // namespace xoj::blocks
