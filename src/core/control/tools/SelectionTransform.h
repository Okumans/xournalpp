/*
 * Xournal++
 *
 * The affine transform that the gestures on a selection apply, plus label-fit scale clamping
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <span>        // for span

#include "util/Matrix.h"     // for Matrix
#include "util/Range.h"      // for Range
#include "util/Rectangle.h"  // for Rectangle

class Element;
class Shape;

/// The box around the selected elements: its rectangle before it is turned, the box for snapping, and the angle by
/// which both are turned about the middle of the box for snapping
struct SelectionFrame {
    xoj::util::Rectangle<double> bounds;
    xoj::util::Rectangle<double> snapped;
    double rotation = 0;

    bool operator==(const SelectionFrame&) const = default;

    /// The upright box around the turned one
    Range extent() const;
};

/// What the gestures on a selection do to every element, as one value: move, then scale about (sx0, sy0), then rotate
/// about (rx, ry).
struct SelectionTransform {
    double mx = 0, my = 0;
    bool scale = false;
    double sx0 = 0, sy0 = 0, fx = 1, fy = 1;
    bool rotate = false;
    double rx = 0, ry = 0, angle = 0;
    bool restoreLineWidth = false;

    void apply(Element& e) const;
    /// The same for the points of a picture
    xoj::util::Matrix matrix() const;
};

/// Clamps a resize factor so that every labelled closed shape keeps its label inside. `transformAt(f)` is the
/// transform for factor f on the dragged axis/axes. Bisection on |f| between the request and 1 (always fits, by the
/// grow-to-fit invariant), sign kept; 24 iterations.
/// A labelled shape cannot be mirrored through zero (ruling 13): if `requested <= 0`, bisects between 0 and 1 to
/// return the smallest positive factor that still fits.
double clampScaleForLabels(std::span<const Shape* const> labelled, double requested,
                           const std::function<SelectionTransform(double)>& transformAt);
