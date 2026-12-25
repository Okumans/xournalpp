/*
 * Xournal++
 *
 * The affine transform that finalising a selection applies, plus label-fit scale clamping
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function
#include <optional>    // for optional
#include <span>        // for span

#include "util/Rectangle.h"  // for Rectangle

class Element;
class Shape;

/// What finalising the selection does to every element, as one value: move, then scale about (sx0, sy0) in the
/// selection's rotated frame, then rotate about (rx, ry). makeMoveEffective is apply() on each element.
struct SelectionTransform {
    double mx = 0, my = 0;
    bool scale = false;
    double sx0 = 0, sy0 = 0, fx = 1, fy = 1;
    bool rotate = false;
    double rx = 0, ry = 0, angle = 0;
    bool restoreLineWidth = false;

    void apply(Element& e) const;
    bool isIdentity() const;
};

/// A scale about (x0, y0) along axes turned by the selection's rotation, as Element::scale takes it
struct SelectionScale {
    double x0 = 0, y0 = 0, fx = 1, fy = 1;
};

/**
 * What resizing the selection's frame from `from` to `to` does to the elements, on top of what `from` did: the step an
 * undo action takes back. `from` and `to` are the frame the elements are drawn and finalised from (not the snapped box,
 * which has no height for a horizontal line); the frames turn by `rotation` about the middle of their snapped boxes.
 * Nothing if the size did not change.
 */
std::optional<SelectionScale> scaleBetween(const xoj::util::Rectangle<double>& from,
                                           const xoj::util::Rectangle<double>& fromSnapped,
                                           const xoj::util::Rectangle<double>& to,
                                           const xoj::util::Rectangle<double>& toSnapped, double rotation);

/// Clamps a resize factor so that every labelled closed shape keeps its label inside. `transformAt(f)` is the
/// transform for factor f on the dragged axis/axes. Bisection on |f| between the request and 1 (always fits, by the
/// grow-to-fit invariant), sign kept; 24 iterations.
/// A labelled shape cannot be mirrored through zero (ruling 13): if `requested <= 0`, bisects between 0 and 1 to
/// return the smallest positive factor that still fits.
double clampScaleForLabels(std::span<const Shape* const> labelled, double requested,
                           const std::function<SelectionTransform(double)>& transformAt);
