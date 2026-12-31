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

#include "control/xml/XmlNode.h"       // for XmlNode
#include "control/xojfile/XmlAttrs.h"  // for xml_attrs
#include "model/RectangularElement.h"  // for RectangularElement

namespace xoj::xojfile {

inline std::vector<double> matrixOf(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return {m.xx, m.yx, m.xy, m.yy, m.shift.x, m.shift.y};
}

/**
 * Says the upright box around the element. Every picture and formula has to have it: versions which know no matrix
 * (1.3.8) refuse the whole file without it, and show what has one stretched into the box. This version reads the matrix
 * where there is one. The bytes of the picture are never made anew for it
 */
inline void writeUprightBox(XmlNode& tag, const RectangularElement& e) {
    Range r(e.getBoundingBox());
    tag.setAttrib(xoj::xml_attrs::LEFT_POS_STR, r.minX);
    tag.setAttrib(xoj::xml_attrs::TOP_POS_STR, r.minY);
    tag.setAttrib(xoj::xml_attrs::RIGHT_POS_STR, r.maxX);
    tag.setAttrib(xoj::xml_attrs::BOTTOM_POS_STR, r.maxY);
}

inline bool nearEnough(double a, double b) { return std::abs(a - b) < 1e-8; }

inline bool isPositiveScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return nearEnough(m.yx, 0.) && nearEnough(m.xy, 0.) && m.xx > 0. && m.yy > 0.;
}

inline bool isHomogeneousScaling(const RectangularElement& e) {
    const auto& m = e.getTransformation();
    return isPositiveScaling(e) && nearEnough(m.xx, m.yy);
}

}  // namespace xoj::xojfile
