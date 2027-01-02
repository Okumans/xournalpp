/*
 * Xournal++
 *
 * Pinch and Ctrl+wheel zoom handling for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional

#include <gtk/gtk.h>  // for GtkWidget, GtkGesture, GtkEventController

#include "util/Point.h"  // for Point

#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue

namespace xoj::blocks {

/// Handles Ctrl+wheel and two-finger pinch zoom; plain wheel always propagates to the panel
class AreaZoom final {
public:
    struct Hooks {
        std::function<void()> cancelActiveDrag;
        std::function<std::optional<xoj::util::Point<double>>()> fallbackPosition;
        std::function<void(GtkGesture*)> onZoomAttached;
    };

    AreaZoom(GtkWidget* widget, const AreaInputHost& host, AreaQueue& queue, Hooks hooks);
    ~AreaZoom();

    AreaZoom(const AreaZoom&) = delete;
    AreaZoom& operator=(const AreaZoom&) = delete;

    void sync(bool wantZoom, bool wantPinchGesture);
    void detach();
    void unmapped();

    void clearPending() { pendingZoom.reset(); }
    bool hasPending() const { return pendingZoom.has_value(); }
    GtkGesture* zoomGesture() const { return zoom; }

    /// Flushes a frame-bundled zoom. @return false if the widget died during the callback
    bool flushFrame(bool dragging);

    /// Shared core called by both GTK signal handlers and tests
    bool beginPinch(double cx, double cy, double initialScale = 1.0);
    void updatePinch(double scale, double cx, double cy, std::optional<xoj::util::Point<double>> explicitDelta = {});
    void endPinch();
    bool handleWheel(double dy, bool ctrl, double x, double y, bool surfaceUnits);

private:
    void ensureZoomController(bool need);
    void ensureScrollController(bool need);
    void applyZoomDelta(double scale, double cx, double cy, double dx, double dy);

    gboolean onScroll(GtkEventControllerScroll* ctrl, gdouble dx, gdouble dy);
    void onZoomBegin(GtkGesture* gesture);
    void onZoomChange(GtkGestureZoom* gesture, gdouble scale);
    void onZoomEnd(GtkGesture* gesture);

    GtkWidget* const widget;
    const AreaInputHost& host;
    AreaQueue& queue;
    Hooks hooks;

    GtkGesture* zoom = nullptr;
    GtkEventController* scroll = nullptr;

    bool zoomActive = false;
    double lastZoomScale = 1.0;
    xoj::util::Point<double> lastZoomCenter{};
    std::optional<AreaEvent> pendingZoom;
};

}  // namespace xoj::blocks
