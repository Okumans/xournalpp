/*
 * Xournal++
 *
 * Pointer hover and post-draw re-hover handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional

#include <gtk/gtk.h>  // for GtkWidget, GtkEventController, GtkEventControllerMotion

#include "util/Point.h"  // for Point

#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue

namespace xoj::blocks {

/// Tracks pointer hover, clears hover overlays on leave, and schedules one re-hover after external redraws or releases
class AreaHover final {
public:
    AreaHover(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, std::function<bool()> isDragging);
    ~AreaHover();

    AreaHover(const AreaHover&) = delete;
    AreaHover& operator=(const AreaHover&) = delete;

    void sync(bool wantHover, bool dragging);
    void detach();
    void unmapped();
    void afterDraw(bool fromHover, bool dragging);

    void notePointer(xoj::util::Point<double> pos, AreaDevice device, bool updateDevice);
    void clearPending() { pendingHover.reset(); }
    void scheduleRehover();
    bool hasPending() const { return pendingHover.has_value(); }
    std::optional<xoj::util::Point<double>> fallbackPosition() const;

    /// Flushes a frame-bundled hover. @return false if the widget died during the callback
    bool flushFrame(bool dragging);

private:
    void ensureController(bool need);
    void onEnterOrMotion(GtkEventControllerMotion* ctrl, double x, double y);
    void onLeave();

    GtkWidget* const widget;
    const AreaInputHost& host;
    AreaQueue& queue;
    std::function<bool()> isDragging;

    GtkEventController* motion = nullptr;
    bool pointerInside = false;
    xoj::util::Point<double> lastPointer{};
    AreaDevice lastPointerDevice = AreaDevice::MOUSE;
    AreaEvent lastHoverEvent{};
    std::optional<AreaEvent> pendingHover;
};

}  // namespace xoj::blocks
