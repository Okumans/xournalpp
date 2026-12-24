/*
 * Xournal++
 *
 * The background color of a text range as a Pango attribute of its own type.
 *
 * Pango draws PANGO_ATTR_BACKGROUND glyph run by glyph run, so the background of a run covers what the glyphs before it
 * and above it draw outside of their box. Pango ignores this type: the views paint it below the whole layout
 * (xoj::view::drawTextHighlights). Being an attribute, it moves with the text like any other (e.g. pre-edit strings).
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include <pango/pango.h>  // for PangoAttribute

#include "util/Color.h"  // for Color

namespace xoj::text {

/// A new attribute (transfer full) covering the whole text; set its start_index and end_index
PangoAttribute* newHighlightAttribute(Color color);

/// The color (with alpha) if the attribute is a highlight
std::optional<Color> highlightColorOf(const PangoAttribute* attribute);

}  // namespace xoj::text
