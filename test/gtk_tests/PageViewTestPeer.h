/*
 * Xournal++
 *
 * What the GTK tests read of a page view
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <mutex>
#include <vector>

#include <cairo.h>

#include "gui/PageView.h"
#include "util/Rectangle.h"

struct PageViewTestPeer {
    /// Forget everything pending, so the next rerenderRect() is recorded rather than folded into a full rerender
    static void resetPending(XojPageView* v) {
        std::lock_guard lock(v->repaintRectMutex);
        v->rerenderRects.clear();
        v->rerenderComplete = false;
    }
    static std::vector<xoj::util::Rectangle<double>> pending(XojPageView* v) {
        std::lock_guard lock(v->repaintRectMutex);
        return v->rerenderRects;
    }
    /// The surface of the page buffer, or nullptr before the first render
    static cairo_surface_t* buffer(XojPageView* v) {
        std::lock_guard lock(v->drawingMutex);
        return v->buffer.isInitialized() ? cairo_get_target(v->buffer.get()) : nullptr;
    }
};
