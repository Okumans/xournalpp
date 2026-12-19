/*
 * Xournal++
 *
 * Click hit-testing of live shapes. Pure geometry, no GTK. The tolerance is in screen pixels, so a shape stays as
 * easy to hit when zoomed out.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/interaction/ElementInteraction.h"  // for Hit, HitKind

class Shape;

namespace xoj::shape {

/// How far from a shape's stroke a click still hits it, in screen pixels (divided by the zoom for page units).
/// Only shapes use this. Strokes, text and images keep xoj::interaction::DEFAULT_HIT_RADIUS: a wider radius
/// there would make it hard to start a PDF text selection next to a highlighter stroke.
constexpr double HIT_TOLERANCE_PX = 6.0;

/**
 * Where (x, y), in page coordinates, lies relative to the shape.
 *  - Outline: within HIT_TOLERANCE_PX / zoom of the stroke (measured from the stroke's edge), or inside a filled
 *    closed shape. `distance` is the page distance to the stroke edge, 0 on the stroke or inside the fill.
 *  - Interior: inside the outline of a closed shape without fill, further than the tolerance from the stroke.
 *    `distance` is the page distance to the stroke edge.
 *  - None: anywhere else.
 */
xoj::interaction::Hit hitTest(const Shape& s, double x, double y, double zoom);

}  // namespace xoj::shape
