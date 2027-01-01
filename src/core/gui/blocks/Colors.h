/*
 * Xournal++
 *
 * The colors of blocks: one table for light, dark and high contrast
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view

#include <gtk/gtk.h>  // for GdkRGBA

namespace xoj::blocks {

/**
 * The shades of a hue. Each text has at least 4.5 (7 in high contrast) on the panel, on every background of the table
 * and on that of the accent, and so do the plain and the dimmed text; found by stepping the lightness of
 * each hue in OKLCH until it had that on all of them.
 */
struct Shades {
    const char* background;
    const char* text;
    const char* strong;  ///< The text in high contrast
};
struct Hue {
    const char* name;
    Shades light;
    Shades dark;
};
/// The last one is the color of the system: its shades are calculated while the program runs, so it has none here
inline constexpr Hue HUES[] = {{"gray", {"#d8d9de", "#53545a", "#38393f"}, {"#434347", "#b3b4bb", "#dedfe6"}},
                               {"red", {"#fecbc6", "#a51e24", "#7a000f"}, {"#66322f", "#ff9a92", "#fed6d1"}},
                               {"orange", {"#ffcdb2", "#8a3f02", "#602a02"}, {"#63361c", "#ff9d63", "#fed6c0"}},
                               {"yellow", {"#fce78b", "#695200", "#483701"}, {"#534106", "#ddb004", "#ffdc7c"}},
                               {"green", {"#b3e9ba", "#036225", "#014316"}, {"#244e2c", "#55cc6f", "#82f797"}},
                               {"teal", {"#93ebed", "#025e61", "#034042"}, {"#014e50", "#0dc9ce", "#05f6fc"}},
                               {"blue", {"#c3dbfe", "#0252ad", "#003779"}, {"#28446b", "#84b7fe", "#cae0fe"}},
                               {"purple", {"#e3cefe", "#7137a4", "#551484"}, {"#4d3964", "#cea3ff", "#e9d8fe"}},
                               {"pink", {"#fec7de", "#9b2065", "#730247"}, {"#623248", "#ff94c5", "#fed3e4"}},
                               {"accent", {}, {}}};

/// Of every background, in pixels
inline constexpr int CORNER = 9;
/// Set on whatever has a background, beside "blocks-bg-<name>" for one of the table
inline constexpr const char* ON_BACKGROUND = "blocks-on";

/// The text of the accent color and the background of it, for any accent
struct AccentShades {
    GdkRGBA background;
    GdkRGBA text;
};
AccentShades accentShades(const GdkRGBA& accent, bool dark, bool highContrast);

/**
 * A color by the name it has in a drawing: a hue of HUES, as it is used for text, or "text", "dimmed", "line" and
 * "panel". nullopt if there is none of this name
 */
std::optional<GdkRGBA> namedColor(std::string_view name, bool dark, bool highContrast);

/// "#rrggbb", and nothing else
bool isOwnColor(const std::string& color);
/// Black or white, whichever can be read better on this color
const char* inkOn(const GdkRGBA& color);
/// "light" or "dark": the tint which marks text on this color, so that the text is still read in inkOn()
const char* markOn(const GdkRGBA& color);

/// From now on the classes of the colors exist, and follow the theme and the accent of the system
void useColors();
/// Gives the classes the shades of this theme. useColors() does it by itself: this is for tests
void showColors(bool dark, bool highContrast);

}  // namespace xoj::blocks
