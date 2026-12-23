#include "Shadow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

#include <graphene.h>

#include "util/raii/CairoWrappers.h"
#include "util/raii/GObjectSPtr.h"

namespace {
/// An outset box shadow with square corners, as in CSS (the blur is two standard deviations of the gaussian)
struct ShadowLayer {
    int offsetY;
    int blur;
    int spread;
    double opacity;
};

constexpr std::array<ShadowLayer, 3> LAYERS = {{{0, 0, 1, 0.06}, {1, 3, 0, 0.10}, {2, 10, 0, 0.10}}};
/// The colour of the shadow is rgb(0 0 6)
constexpr double SHADOW_BLUE = 6.0 / 255.0;

/// How far the layers reach beyond the page on one side, `towards` being their offset in that direction (-1, 0 or 1)
constexpr int reach(int towards) {
    int size = 0;
    for (const auto& l: LAYERS) {
        size = std::max(size, l.spread + l.blur + towards * l.offsetY);
    }
    return size;
}
/// The offsets are downwards: the shadow reaches least at the top and most at the bottom
constexpr int TOP = reach(-1);
constexpr int LEFT = reach(0);
constexpr int RIGHT = reach(0);
constexpr int BOTTOM = reach(1);
/// How far into the page's edge, from a corner, the other edge still shapes the shadow
constexpr int CORNER = BOTTOM;
/// Side of the smallest page whose edges each have a stretch unaffected by the corners
constexpr int SMALLEST_SIDE = 2 * CORNER + 1;
/// Length of the edge images cairo repeats: it takes far longer to stretch a single row of pixels than to copy a strip.
/// The textures are a single row, stretched: GTK's renderers are fastest with that.
constexpr int EDGE_LENGTH = 256;
/// Image pixels per canvas pixel the shadow is computed at
constexpr int SAMPLES = 2;

/// How much of the gaussian-blurred interval [from, to] is at position p
double coverage(double p, double from, double to, int blur) {
    if (blur == 0) {
        return p > from && p < to ? 1.0 : 0.0;
    }
    const double k = std::numbers::sqrt2 / blur;  // 1 / (sigma * sqrt(2))
    return 0.5 * (std::erf((p - from) * k) - std::erf((p - to) * k));
}

/// A part of the canvas, relative to the page's top left corner
struct Area {
    int x;
    int y;
    int width;
    int height;
};

/// The mean of the pixels, for screens at scale 1
xoj::util::CairoSurfaceSPtr halve(cairo_surface_t* source) {
    xoj::util::CairoSurfaceSPtr result(
            cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cairo_image_surface_get_width(source) / SAMPLES,
                                       cairo_image_surface_get_height(source) / SAMPLES),
            xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(result.get()), xoj::util::adopt);
    cairo_scale(cr.get(), 1.0 / SAMPLES, 1.0 / SAMPLES);
    cairo_set_source_surface(cr.get(), source, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr.get()), CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(cairo_get_source(cr.get()), CAIRO_EXTEND_PAD);
    cairo_set_operator(cr.get(), CAIRO_OPERATOR_SOURCE);
    cairo_paint(cr.get());
    return result;
}

/// The shadow of a page of the given size, over `area`; the page itself stays clear
xoj::util::CairoSurfaceSPtr renderShadow(int pageWidth, int pageHeight, const Area& area) {
    const int w = area.width * SAMPLES;
    const int h = area.height * SAMPLES;
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    cairo_surface_flush(surface.get());
    uint8_t* data = cairo_image_surface_get_data(surface.get());
    if (!data) {
        return surface;
    }
    const int stride = cairo_image_surface_get_stride(surface.get());

    // A shadow of a rectangle is the product of what each axis covers
    std::vector<std::array<double, LAYERS.size()>> columns(static_cast<size_t>(w));
    for (int i = 0; i < w; ++i) {
        const double x = area.x + (i + 0.5) / SAMPLES;
        for (size_t n = 0; n < LAYERS.size(); ++n) {
            const auto& l = LAYERS[n];
            columns[static_cast<size_t>(i)][n] = coverage(x, -l.spread, pageWidth + l.spread, l.blur);
        }
    }

    for (int j = 0; j < h; ++j) {
        const double y = area.y + (j + 0.5) / SAMPLES;
        std::array<double, LAYERS.size()> row{};
        for (size_t n = 0; n < LAYERS.size(); ++n) {
            const auto& l = LAYERS[n];
            row[n] = l.opacity * coverage(y, l.offsetY - l.spread, pageHeight + l.offsetY + l.spread, l.blur);
        }
        auto* out = reinterpret_cast<uint32_t*>(data + static_cast<std::ptrdiff_t>(j) * stride);
        for (int i = 0; i < w; ++i) {
            const double x = area.x + (i + 0.5) / SAMPLES;
            if (x > 0 && x < pageWidth && y > 0 && y < pageHeight) {
                out[i] = 0;
                continue;
            }
            double clear = 1.0;
            for (size_t n = 0; n < LAYERS.size(); ++n) {
                clear *= 1.0 - row[n] * columns[static_cast<size_t>(i)][n];
            }
            const double alpha = 1.0 - clear;
            const auto a = static_cast<uint32_t>(std::lround(alpha * 255.0));
            const auto b = static_cast<uint32_t>(std::lround(alpha * SHADOW_BLUE * 255.0));
            out[i] = (a << 24) | b;  // premultiplied
        }
    }
    cairo_surface_mark_dirty(surface.get());
    return surface;
}

xoj::util::GObjectSPtr<GdkTexture> textureFromCairoSurface(cairo_surface_t* surface) {
    cairo_surface_flush(surface);
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    const auto stride = static_cast<size_t>(cairo_image_surface_get_stride(surface));
    GBytes* bytes = g_bytes_new(cairo_image_surface_get_data(surface), stride * static_cast<size_t>(h));
    xoj::util::GObjectSPtr<GdkTexture> texture(gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, stride),
                                               xoj::util::adopt);
    g_bytes_unref(bytes);
    return texture;
}

/// The same pixels for both ways of drawing
/// A part of the shadow: the same pixels for both ways of drawing
struct Image {
    /// Image pixels per canvas pixel
    int density = 1;
    /// For cairo
    xoj::util::CairoSurfaceSPtr surface;
    /// For render nodes
    xoj::util::GObjectSPtr<GdkTexture> texture;
};

xoj::util::CairoSurfaceSPtr renderImage(int pageWidth, int pageHeight, const Area& area, int density) {
    auto surface = renderShadow(pageWidth, pageHeight, area);
    return density == SAMPLES ? std::move(surface) : halve(surface.get());
}

/// The surface shows `area`, the texture `textureArea`
Image makeImage(int pageWidth, int pageHeight, const Area& area, const Area& textureArea, int density) {
    Image image;
    image.density = density;
    image.surface = renderImage(pageWidth, pageHeight, area, density);
    image.texture = textureFromCairoSurface(renderImage(pageWidth, pageHeight, textureArea, density).get());
    return image;
}

/// Where the shadow of a page is split along an axis of this length: before the page, the end of the corner, the edge,
/// the corner at the far end and what reaches beyond
constexpr std::array<int, 4> cuts(int length, int before, int after) {
    return {-before, CORNER, length - CORNER, length + after};
}

/// The area of the corner or edge in row and column (0..2) around a page. Edges stop at the page: nothing is under it.
constexpr Area pieceArea(size_t row, size_t column, int width, int height) {
    const auto xs = cuts(width, LEFT, RIGHT);
    const auto ys = cuts(height, TOP, BOTTOM);
    Area area{xs[column], ys[row], xs[column + 1] - xs[column], ys[row + 1] - ys[row]};
    if (column == 1) {  // top and bottom edge
        area.y = row == 0 ? -TOP : height;
        area.height = row == 0 ? TOP : BOTTOM;
    }
    if (row == 1) {  // left and right edge
        area.x = column == 0 ? -LEFT : width;
        area.width = column == 0 ? LEFT : RIGHT;
    }
    return area;
}

/// Calls piece(row, column) for the four corners and the four edges
template <class Piece>
void forEachPiece(Piece&& piece) {
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column) {
            if (row != 1 || column != 1) {
                piece(row, column);
            }
        }
    }
}

using Images = std::array<Image, 8>;

/// The corners and edges of a template page's shadow, in the order of forEachPiece()
Images makeEdgesAndCorners(int density) {
    constexpr int side = 2 * CORNER + EDGE_LENGTH;
    Images images;
    size_t n = 0;
    forEachPiece([&](size_t row, size_t column) {
        const Area area = pieceArea(row, column, side, side);
        Area slice = area;
        if (column == 1) {
            slice.width = 1;
        }
        if (row == 1) {
            slice.height = 1;
        }
        images[n++] = makeImage(side, side, area, slice, density);
    });
    return images;
}

const Images& edgesAndCorners(int density) {
    if (density == 1) {
        static const Images images = makeEdgesAndCorners(1);
        return images;
    }
    static const Images images = makeEdgesAndCorners(SAMPLES);
    return images;
}

/// Calls place(image, area) for the images making up the shadow of a page of this size
template <class Place>
void forEachImage(int width, int height, double scale, Place&& place) {
    if (width <= 0 || height <= 0) {
        return;
    }
    const int density = scale > 1 ? SAMPLES : 1;
    if (width < SMALLEST_SIDE || height < SMALLEST_SIDE) {
        // The corners run into each other: one image of the whole shadow. Only tiny pages, so it stays cheap.
        const Area whole{-LEFT, -TOP, width + LEFT + RIGHT, height + TOP + BOTTOM};
        place(makeImage(width, height, whole, whole, density), whole);
        return;
    }

    const auto& images = edgesAndCorners(density);
    size_t n = 0;
    forEachPiece([&](size_t row, size_t column) { place(images[n++], pieceArea(row, column, width, height)); });
}
}  // namespace

auto Shadow::getShadowBottomRightSize() -> int { return std::max(RIGHT, BOTTOM); }

auto Shadow::getShadowTopLeftSize() -> int { return std::max(TOP, LEFT); }

void Shadow::drawShadow(cairo_t* cr, int x, int y, int width, int height, double scale) {
    forEachImage(width, height, scale, [&](const Image& image, const Area& area) {
        cairo_surface_t* surface = image.surface.get();
        const int tileWidth = cairo_image_surface_get_width(surface) / image.density;
        const int tileHeight = cairo_image_surface_get_height(surface) / image.density;
        // An edge is longer or shorter than its image: repeat it, copied rather than stretched
        for (int top = 0; top < area.height; top += tileHeight) {
            for (int left = 0; left < area.width; left += tileWidth) {
                cairo_save(cr);
                cairo_translate(cr, x + area.x + left, y + area.y + top);
                cairo_scale(cr, 1.0 / image.density, 1.0 / image.density);
                cairo_set_source_surface(cr, surface, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
                cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
                cairo_rectangle(cr, 0, 0, std::min(tileWidth, area.width - left) * image.density,
                                std::min(tileHeight, area.height - top) * image.density);
                cairo_fill(cr);
                cairo_restore(cr);
            }
        }
    });
}

void Shadow::drawShadowNodes(GtkSnapshot* snapshot, double x, double y, int width, int height, double scale) {
    forEachImage(width, height, scale, [&](const Image& image, const Area& area) {
        const auto rect = GRAPHENE_RECT_INIT(static_cast<float>(x + area.x), static_cast<float>(y + area.y),
                                             static_cast<float>(area.width), static_cast<float>(area.height));
        // A texture node, not a texture scale node: on HiDPI the GPU renderer draws the latter at 1x and upscales it
        gtk_snapshot_append_texture(snapshot, image.texture.get(), &rect);
    });
}
