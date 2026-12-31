/*
 * Xournal++
 *
 * How large a picture is shown, and a copy of it in the pixels of the screen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/Size.h"                // for Size
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr

namespace xoj::blocks {

/// No picture of a panel is higher
inline constexpr int MOST_PICTURE_HEIGHT = 400;

/// In the pixels of GTK: never larger than the picture is, at most `width` wide and MOST_PICTURE_HEIGHT high, with
/// its proportions. A width below 0 is no limit
xoj::util::Size<int> shownSize(int width, int height, int atMost);

/// The pixels which the screen has for a picture shown in this size, never more than the picture has itself
xoj::util::Size<int> pixelsFor(xoj::util::Size<int> picture, xoj::util::Size<int> shown, int scale);

/// A smaller copy. It reads `source` only, so it may run beside the main thread
xoj::util::raii::CairoSurfaceSPtr scaledCopy(cairo_surface_t* source, xoj::util::Size<int> pixels);

}  // namespace xoj::blocks
