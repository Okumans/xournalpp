/*
 * Xournal++
 *
 * The transformation of an element with a box, as the tags have it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>   // for abs
#include <vector>  // for vector

#include "model/RectangularElement.h"  // for RectangularElement

namespace xoj::xojfile {

inline std::vector<double> matrixOf(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return {m.xx, m.yx, m.xy, m.yy, m.shift.x, m.shift.y};
}

inline bool nearEnough(double a, double b) { return std::abs(a - b) < 1e-8; }

inline bool isPositiveScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && m.xx > 0.;
}

inline bool isHomogeneousScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return isPositiveScaling(e) && nearEnough(m.xx, m.yy);
}

}  // namespace xoj::xojfile
