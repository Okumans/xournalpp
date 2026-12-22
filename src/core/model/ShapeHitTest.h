/*
 * Xournal++
 *
 * Click hit-testing of live shapes. Pure geometry, no GTK. The tolerance is in screen pixels, so a shape stays as
 * easy to hit when zoomed out.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/interaction/HitResult.h"  // for Hit, HitKind, HitPurpose

class Shape;

namespace xoj::shape {

/// How far from a shape's stroke a click still hits it, in screen pixels (divided by the zoom for page units).
/// Only shapes use this. Strokes, text and images keep xoj::interaction::CLASSIC_PICK_RADIUS: a wider radius
/// there would make it hard to start a PDF text selection next to a highlighter stroke.
constexpr double HIT_TOLERANCE_PX = 6.0;

/**
 * Where (x, y), in page coordinates, lies relative to the shape.
 *  - For HitPurpose::Pick and HitPurpose::Activate, the tolerance is HIT_TOLERANCE_PX / zoom:
 *    - Outline: within the tolerance of the stroke (measured from the stroke's edge), inside a solid arrow head,
 *      inside a solid closed shape, or on the label's text (its bounding box). `distance` is the page distance to the
 *      stroke edge; 0 on the stroke or in a head. Inside the solid fill or on the label text but beyond the tolerance,
 *      the distance is the tolerance itself: a stroke or an outline hit nearby ranks above them. Only an opaque fill
 *      occludes.
 *    - Interior (HitPurpose::Activate only): inside a closed shape that is not solid (no fill, or a fill with zero
 *      alpha), beyond the tolerance and off the label text. `distance` is the page distance to the stroke edge. For
 *      HitPurpose::Pick the same point is None, so a click on the empty inside never picks the shape.
 *  - For HitPurpose::Bind (closed shapes only; all other shapes return None):
 *    - Outline: inside the shape or strictly closer than BIND_SNAP_PX / zoom to the stroke edge. `distance` is the
 *      page distance to the stroke edge even when inside, so the inner of two nested shapes wins. An opaque fill
 *      occludes shapes behind it.
 *  - None: anywhere else, and everywhere for a shape with zero opacity (it draws nothing). Lasso and box selection
 *    still pick such a shape.
 */
xoj::interaction::Hit hitTest(const Shape& s, double x, double y, double zoom, xoj::interaction::HitPurpose purpose,
                              double bindSnapPx = xoj::interaction::BIND_SNAP_PX);

}  // namespace xoj::shape
