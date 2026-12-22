/*
 * Xournal++
 *
 * Convert a live shape into plain strokes (for legacy export)
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "Element.h"  // for ElementPtr

class Shape;

namespace xoj::shape {
/**
 * A filled closed shape gives a filled closed stroke first, then one stroke per outline path.
 * Audio fields are copied to the first stroke.
 * A label becomes one unrotated Text last (the old format has no rotated text), at the label box.
 */
auto flattenToElements(const Shape& shape) -> std::vector<ElementPtr>;
}  // namespace xoj::shape
