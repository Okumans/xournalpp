/*
 * Xournal++
 *
 * Shared GDK pointer translation helpers and host callbacks for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>     // for uint64_t
#include <functional>  // for function
#include <memory>      // for shared_ptr
#include <optional>    // for optional
#include <string>      // for string

#include <gtk/gtk.h>  // for GtkWidget, GtkEventController, GdkEvent, GdkDevice

#include "util/Point.h"  // for Point

#include "AreaPainter.h"  // for AreaDevice, AreaEvent, AreaLook, AreaPainter

class Drawing;

namespace xoj::blocks {

/// After BlockView::scheduleUpdate (G_PRIORITY_HIGH_IDLE = 100) and before GDK_PRIORITY_REDRAW (120)
inline constexpr gint AREA_QUEUE_PRIORITY = G_PRIORITY_HIGH_IDLE + 10;

/// What AreaInput and its sub-controllers need from the widget that owns them
struct AreaInputHost {
    std::function<std::shared_ptr<const AreaPainter>()> painter;
    std::function<AreaLook()> look;
    std::function<std::string&()> lastError;
    std::function<void(std::shared_ptr<const Drawing>)> setOverlay;
    std::function<void()> clearOverlay;
    std::function<uint64_t()> redrawSerial;
    std::function<void()> markHoverRedraw;
    std::function<bool()> isDrawFailed;
    std::function<bool&()> tickFailed;
};

AreaDevice areaDeviceOf(GdkEvent* ev, GdkDevice* dev, AreaDevice fallback = AreaDevice::MOUSE);
double areaForceOf(GdkEvent* ev, AreaDevice device);
void fillAreaModifiers(AreaEvent& e, GtkEventController* ctrl);
AreaEvent makeAreaPointerEvent(GtkWidget* widget, GtkEventController* ctrl, double x, double y,
                               AreaDevice fallbackDevice);
xoj::util::Point<double> areaEventPosition(GtkWidget* widget, GdkEvent* ev,
                                           std::optional<xoj::util::Point<double>> fallback);

/// Runs cancel(g) when the plugin is free; captures no widget pointers so it works after the block is removed
void scheduleStandaloneAreaCancel(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                                  AreaLook look);
/// Runs keyUp(e) when the plugin is free; captures no widget pointers so it works after the block is removed
void scheduleStandaloneAreaKeyUp(std::shared_ptr<const AreaPainter> painter, AreaEvent event, AreaLook look);

}  // namespace xoj::blocks
