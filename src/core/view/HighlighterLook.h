/*
 * Xournal++
 *
 * How highlighters are mixed with what lies below them
 *
 * On a light page they are multiplied with it. Where one lies over another color, that hardly shows (yellow below
 * orange only loses a bit of blue), so that area gets a little black, once for each stroke. On a dark page they are
 * screened over it, which can only make lighter: dark colors are painted normally instead, so that they darken.
 *
 * Only the look: the document is not touched.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <vector>

#include <cairo.h>

#include "util/Color.h"
#include "util/Range.h"

#include "HighlightsDrawn.h"  // for HighlightsDrawn
#include "View.h"             // for EditionTreatment

class Stroke;
class XojPage;

namespace xoj::view {

/// How a highlighter of a color is mixed with what lies below it
struct HighlighterInk {
    cairo_operator_t op;
    double opacity;  ///< factor on the opacity the stroke has anyway
};
HighlighterInk highlighterInk(Color color, cairo_operator_t pageOperator);

/// The highlighters of the visible layers of `page` which `color` darkens where `box` lies over them
std::vector<const Stroke*> highlightsToDarken(const XojPage& page, Color color, const Range& box);

/**
 * Darkens where the shape of a highlighter lies over the strokes `below`. Nothing happens, and nothing is made, if
 * there are none. What is painted stays vectors.
 *
 * @param box of the shape, in the coordinates of `cr`
 * @param shape paints the coverage of the highlighter (in any color, full opacity) onto the context it is given
 * @param below as given by highlightsToDarken() or HighlightsDrawn::toDarken()
 * @param strength factor on the darkness, for strokes which are faded themselves
 */
void darkenOverlaps(cairo_t* cr, const Range& box, const std::function<void(cairo_t*)>& shape,
                    const std::vector<const Stroke*>& below, EditionTreatment edition, double strength = 1.0);

}  // namespace xoj::view
