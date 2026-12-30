/*
 * Xournal++
 *
 * The highlighters which have been drawn so far, for the rule of HighlighterLook.h
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>

#include "util/Color.h"
#include "util/Range.h"

class Stroke;

namespace xoj::view {
class HighlightsDrawn {
public:
    void add(const Stroke* s);

    /// Those which `color` darkens where `box` lies over them: of another color, their box touching `box`. None of the
    /// two may be a color which is not seen on a light page
    std::vector<const Stroke*> toDarken(Color color, const Range& box) const;

private:
    std::vector<const Stroke*> strokes;
};
}  // namespace xoj::view
