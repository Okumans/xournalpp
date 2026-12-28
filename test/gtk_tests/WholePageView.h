/*
 * Xournal++
 *
 * A view which makes the canvas compose all of a page anew, for tests of what it shows
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/Range.h"
#include "view/Repaintable.h"
#include "view/overlays/OverlayView.h"

/// Draws nothing all over the page: while a page has it, its tiles cover all of it
struct WholePageView: public xoj::view::OverlayView {
    using xoj::view::OverlayView::OverlayView;
    void draw(cairo_t*) const override {}
    bool isViewOf(const OverlayBase*) const override { return false; }
    Range getOverlayBounds() const override { return Range(0, 0, parent->getWidth(), parent->getHeight()); }
};
