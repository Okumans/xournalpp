/*
 * Xournal++
 *
 * How large a picture is shown
 *
 * @license GNU GPLv2 or later
 */

#include "PictureScale.h"

#include <algorithm>  // for clamp, max, min
#include <cmath>      // for lround

#include <cairo.h>

#include "Picture.h"

namespace xoj::blocks {

int Picture::width() const { return pixels ? cairo_image_surface_get_width(pixels.get()) : 0; }
int Picture::height() const { return pixels ? cairo_image_surface_get_height(pixels.get()) : 0; }

bool PictureBudget::take(const Picture& picture) {
    const size_t size = static_cast<size_t>(picture.width()) * static_cast<size_t>(picture.height());
    if (taken.contains(picture.pixels.get())) {
        return true;
    }
    if (size > left) {
        return false;
    }
    left -= size;
    taken.insert(picture.pixels.get());
    return true;
}

xoj::util::Size<int> shownSize(int width, int height, int atMost) {
    if (width <= 0 || height <= 0) {
        return {0, 0};
    }
    double factor = std::min(1.0, static_cast<double>(MOST_PICTURE_HEIGHT) / height);
    if (atMost >= 0) {
        factor = std::min(factor, static_cast<double>(atMost) / width);
    }
    const auto side = [factor](int of) { return std::max(1, static_cast<int>(std::lround(of * factor))); };
    return {side(width), side(height)};
}

xoj::util::Size<int> pixelsFor(xoj::util::Size<int> picture, xoj::util::Size<int> shown, int scale) {
    return {std::min(picture.width, shown.width * scale), std::min(picture.height, shown.height * scale)};
}

xoj::util::raii::CairoSurfaceSPtr scaledCopy(cairo_surface_t* source, xoj::util::Size<int> pixels) {
    xoj::util::raii::CairoSurfaceSPtr copy(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels.width, pixels.height),
                                           xoj::util::adopt);
    cairo_t* cr = cairo_create(copy.get());
    cairo_scale(cr, static_cast<double>(pixels.width) / cairo_image_surface_get_width(source),
                static_cast<double>(pixels.height) / cairo_image_surface_get_height(source));
    cairo_set_source_surface(cr, source, 0, 0);
    // Without a pale edge
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    // It takes all pixels of the source into account when it makes a picture smaller
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(copy.get());
    return copy;
}

}  // namespace xoj::blocks
