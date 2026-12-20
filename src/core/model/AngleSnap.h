/*
 * Xournal++
 *
 * The angle snap of lines and arrows: the one rule for drawing them with the Shape tool and for dragging their ends.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>    // for atan2, cos, hypot, round, sin
#include <numbers>  // for pi

#include "util/Point.h"  // for Point

namespace xoj::shape {

/// With Shift held, a line or arrow end is turned to a multiple of this angle (15 degrees) about the other end
constexpr double LINEAR_ANGLE_STEP = std::numbers::pi / 12.0;

/// `p` turned about `anchor` to the nearest multiple of `step` radians (measured from the x axis), at the same
/// distance from `anchor`. `anchor` itself stays where it is.
inline xoj::util::Point<double> snapAngleAbout(xoj::util::Point<double> anchor, xoj::util::Point<double> p,
                                               double step = LINEAR_ANGLE_STEP) {
    const double dx = p.x - anchor.x;
    const double dy = p.y - anchor.y;
    const double length = std::hypot(dx, dy);
    if (!(length > 0.0) || !(step > 0.0)) {
        return p;
    }
    const double angle = std::round(std::atan2(dy, dx) / step) * step;
    return {anchor.x + length * std::cos(angle), anchor.y + length * std::sin(angle)};
}

}  // namespace xoj::shape
