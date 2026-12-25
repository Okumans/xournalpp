/*
 * Xournal++
 *
 * The fonts shipped with the program, usable without being installed on the system
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <pango/pango.h>

namespace xoj::fonts {

/// The family of the shipped handwriting font, the default of the text tool
inline constexpr char DEFAULT_FAMILY[] = "Excalifont";

/**
 * @brief The current thread's Pango font map, with the shipped fonts in it
 *
 * Pango keeps one default font map per thread and pages are drawn on several threads: every layout or font list of
 * document text takes its font map from here, never from pango_cairo_font_map_get_default(). Where the font map is
 * fontconfig's (Linux, and Windows as main() sets it up) the fonts are added for the whole process, so GTK's widgets
 * offer them too.
 *
 * A missing or broken font file is logged once and Pango falls back to another font.
 */
PangoFontMap* fontMap();

}  // namespace xoj::fonts
