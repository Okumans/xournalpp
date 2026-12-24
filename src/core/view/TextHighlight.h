/*
 * Xournal++
 *
 * Paints the highlights (background colors) of a text layout
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>        // for cairo_t
#include <pango/pango.h>  // for PangoLayout

namespace xoj::view {

/**
 * Paints the highlight attributes (see TextHighlightAttribute.h) of the layout, whose origin is the origin of `cr`.
 * Call it before the glyphs are drawn. `cr` is left as it was, but without a current path.
 */
void drawTextHighlights(cairo_t* cr, PangoLayout* layout, double opacity = 1.0);

}  // namespace xoj::view
