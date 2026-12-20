/*
 * Xournal++
 *
 * Shared painter for the binding target highlight, used by both ShapePreviewView and EndpointDrag.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_t

#include "model/ShapeGeometry.h"  // for OutlinePath
#include "util/Color.h"           // for Color
#include "util/Point.h"           // for Point
#include "util/Range.h"           // for Range

class Shape;

namespace xoj::view {

/// Immutable snapshot of a binding candidate highlight so it is safe to hold across frames.
struct BindHighlight {
    xoj::shape::OutlinePath outline;
    xoj::util::Point<double> landing;

    /// Builds a highlight around `target`'s outline expanded by BINDING_GAP + strokeWidth / 2, plus a dot at `landing`.
    static BindHighlight fromCandidate(const Shape& target, xoj::util::Point<double> landing);

    /// Page-coordinate bounds covering both the expanded outline stroke and the landing dot at `zoom`.
    Range bounds(double zoom) const;
};

/// Draws the highlight in page coordinates. Line width (3 px) and dot diameter (6 px) are divided by `zoom` so they
/// stay constant on screen at every zoom level.
void paintBindHighlight(cairo_t* cr, const BindHighlight& h, double zoom, Color color);

}  // namespace xoj::view
