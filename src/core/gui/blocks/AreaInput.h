/*
 * Xournal++
 *
 * Coordinates pointer, pen, touch, hover and zoom input for a drawing area
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtk/gtk.h>  // for GtkWidget

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "AreaClock.h"    // for AreaTicker
#include "AreaDrag.h"     // for AreaDrag
#include "AreaHover.h"    // for AreaHover
#include "AreaKeys.h"     // for AreaKeys
#include "AreaPointer.h"  // for AreaInputHost
#include "AreaQueue.h"    // for AreaQueue
#include "AreaZoom.h"     // for AreaZoom

namespace xoj::blocks {

/**
 * Coordinates the queue, drag, hover and zoom controllers of a drawing area. No callback runs inside a GTK event:
 * discrete events (press, release, cancel) run from AreaQueue in order, while move, hover and zoom are bundled to at
 * most one call per frame. Attaches no controllers for an area without handlers.
 */
class AreaInput final {
public:
    AreaInput(GtkWidget* widget, AreaInputHost host);
    ~AreaInput();

    AreaInput(const AreaInput&) = delete;
    AreaInput& operator=(const AreaInput&) = delete;

    /// Attaches or detaches controllers to match the current painter's handlers
    void sync();
    /// Called when the area's visibility on screen changes (ticks only run while seen)
    void setSeen(bool seen);
    /// Called when the widget leaves the screen: cancels an active drag and stops pending frame work
    void unmapped();
    /// Still mapped, but nobody sees it: scrolled far away, in a hidden sidebar, or in a minimized window
    void outOfSight();
    /// Called after a drawing succeeds: re-runs hover if the pointer is inside and hover did not ask for this draw
    void afterDraw(bool fromHover);
    /// Cancels an active drag (e.g. Escape, a second finger, loss of window/block, or app locked)
    void cancelActiveDrag();

    bool isDragging() const { return drag.isDragging(); }

    /// Delegates to AreaZoom's shared pinch/wheel entry points for tests without touch/XTest hardware
    void simulatePinchBegin(double cx, double cy);
    void simulatePinchChange(double scale, double cx, double cy);
    void simulatePinchEnd();
    bool simulateWheel(double dy, bool ctrl, double x, double y);

private:
    void onFrameTick();

    GtkWidget* const widget;
    AreaInputHost host;
    AreaQueue queue;
    AreaHover hover;
    AreaDrag drag;
    AreaZoom zoom;
    AreaKeys keys;
    AreaTicker ticker;
    xoj::util::AliveFlag alive;
};

}  // namespace xoj::blocks
