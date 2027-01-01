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

void runKeyUpWhenFree(std::shared_ptr<const AreaPainter> painter, AreaEvent event, AreaLook look) {
    if (!painter || !painter->has(AreaHandler::KEY_UP)) {
        return;
    }
    if (!painter->isFree()) {
        painter->whenFree([painter, event = std::move(event), look]() mutable {
            runKeyUpWhenFree(std::move(painter), std::move(event), look);
        });
        return;
    }
    const AreaCallResult res = painter->call(AreaHandler::KEY_UP, event, nullptr, look);
    if (!res.ok && !res.error.empty()) {
        painter->reportError(res.error);
    }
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

void scheduleStandaloneAreaCancel(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                                  AreaLook look) {
    struct CancelTask {
        std::shared_ptr<const AreaPainter> painter;
        std::shared_ptr<const void> dragData;
        AreaLook look;
    };
    auto* task = new CancelTask{std::move(painter), std::move(dragData), std::move(look)};
    g_idle_add_full(
            AREA_QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                auto* t = static_cast<CancelTask*>(d);
                runCancelWhenFree(std::move(t->painter), std::move(t->dragData), t->look);
                return G_SOURCE_REMOVE;
            },
            task, +[](gpointer d) { delete static_cast<CancelTask*>(d); });
}

void scheduleStandaloneAreaKeyUp(std::shared_ptr<const AreaPainter> painter, AreaEvent event, AreaLook look) {
    struct KeyUpTask {
        std::shared_ptr<const AreaPainter> painter;
        AreaEvent event;
        AreaLook look;
    };
    auto* task = new KeyUpTask{std::move(painter), std::move(event), std::move(look)};
    g_idle_add_full(
            AREA_QUEUE_PRIORITY,
            +[](gpointer d) -> gboolean {
                auto* t = static_cast<KeyUpTask*>(d);
                runKeyUpWhenFree(std::move(t->painter), std::move(t->event), t->look);
                return G_SOURCE_REMOVE;
            },
            task, +[](gpointer d) { delete static_cast<KeyUpTask*>(d); });
}

}  // namespace xoj::blocks
