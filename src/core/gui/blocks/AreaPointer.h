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

#include "util/Point.h"             // for Point
#include "util/raii/GSourceURef.h"  // for GSourceURef

#include "AreaPainter.h"  // for AreaDevice, AreaEvent, AreaLook, AreaPainter

class Drawing;

namespace xoj::blocks {

/// After BlockView::scheduleUpdate (G_PRIORITY_HIGH_IDLE = 100) and before GDK_PRIORITY_REDRAW (120)
inline constexpr gint AREA_QUEUE_PRIORITY = G_PRIORITY_HIGH_IDLE + 10;
/// Short retry interval when `whenFree()` cannot register an event-driven wakeup (e.g. pen on page)
inline constexpr guint AREA_BUSY_RETRY_MS = 20;

/// What AreaInput and its sub-controllers need from the widget that owns them
struct AreaInputHost {
    std::function<std::shared_ptr<const AreaPainter>()> painter;
    std::function<AreaLook()> look;
    std::function<std::string&(AreaHandler)> lastError;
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
inline constexpr auto ANY_BUTTON =
        GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK | GDK_BUTTON4_MASK | GDK_BUTTON5_MASK;

/// Whether the pointer holds any button down now, also one whose press the area did not get
bool isPointerButtonDown(GtkWidget* widget);

AreaEvent makeAreaPointerEvent(GtkWidget* widget, GtkEventController* ctrl, double x, double y,
                               AreaDevice fallbackDevice);
xoj::util::Point<double> areaEventPosition(GtkWidget* widget, GdkEvent* ev,
                                           std::optional<xoj::util::Point<double>> fallback);

/**
 * Waits for `painter` to become free: uses `whenFree()` without polling for jobs and blocked app, and falls back to a
 * short timer (`AREA_BUSY_RETRY_MS`) when the owner is still alive but `whenFree()` returns false (for example while a
 * pen writes on the page).
 * @return false only when `painter` or its owner is gone (`!isAlive()`).
 */
bool waitUntilAreaFree(const std::shared_ptr<const AreaPainter>& painter, xoj::util::GSourceURef& retrySource,
                       std::function<void()> wake);

/// Runs cancel(g) when the plugin is free; captures no widget pointers so it works after the block is removed
void scheduleStandaloneAreaCancel(std::shared_ptr<const AreaPainter> painter, std::shared_ptr<const void> dragData,
                                  AreaLook look);
/// Runs keyUp(e) when the plugin is free; captures no widget pointers so it works after the block is removed
void scheduleStandaloneAreaKeyUp(std::shared_ptr<const AreaPainter> painter, AreaEvent event, AreaLook look);

/// Reports an error from a callback that destroyed its own block while the plugin is still alive
inline void reportIfAreaDied(const std::shared_ptr<const AreaPainter>& painter, const AreaCallResult& res) {
    if (painter && !res.ok && !res.error.empty()) {
        painter->reportError(res.error);
    }
}

}  // namespace xoj::blocks
