#include "RenderedPart.h"

#include <algorithm>  // for clamp, max, min
#include <cmath>      // for ceil, floor, lround
#include <cstdint>    // for uint8_t
#include <cstring>    // for memcpy
#include <utility>    // for move, swap

#include "util/Assert.h"  // for xoj_assert

using xoj::gui::PageTextureTile;
using xoj::gui::RenderedPart;

/// In pixels of the mask, but for the rounding to a multiple of its scale
constexpr int TILE_SIZE = 512;

static int scaleOf(const xoj::view::Mask& mask) {
    return std::max(1, static_cast<int>(std::lround(mask.getDpiScale())));
}
static int tileSizeOf(const xoj::view::Mask& mask) {
    const int scale = scaleOf(mask);
    return std::max(scale, (TILE_SIZE / scale) * scale);
}

namespace {
/// Pixels of a mask: from the first one to before the last one
struct PixelArea {
    int x0, y0, x1, y1;
};
}  // namespace

/// The pixels under an area in page coordinates, with `padding` around it
static PixelArea pixelsUnder(const xoj::view::Mask& mask, const Range& area, int padding) {
    const auto pixel = [scale = scaleOf(mask)](double v, int offset, int padding, int size) {
        return static_cast<int>(std::clamp((v - offset) * scale + padding, 0.0, static_cast<double>(size)));
    };
    const double zoom = mask.getZoom();
    const int width = mask.getPixelWidth();
    const int height = mask.getPixelHeight();
    return {pixel(std::floor(area.minX * zoom), mask.getXOffset(), -padding, width),
            pixel(std::floor(area.minY * zoom), mask.getYOffset(), -padding, height),
            pixel(std::ceil(area.maxX * zoom), mask.getXOffset(), padding, width),
            pixel(std::ceil(area.maxY * zoom), mask.getYOffset(), padding, height)};
}

xoj::view::Mask RenderedPart::replace(xoj::view::Mask&& render) {
    xoj::view::Mask before = std::move(render);
    std::swap(this->mask, before);
    this->allDirty = true;
    this->dirtyArea = Range();
    return before;
}

void RenderedPart::reset() {
    this->mask.reset();
    clearTextures();
}

void RenderedPart::clearTextures() {
    this->tiles.clear();
    this->columns = 0;
    this->allDirty = true;
    this->dirtyArea = Range();
}

void RenderedPart::markDirty(const Range& area) {
    if (this->allDirty) {
        return;
    }
    if (area.isValid()) {
        this->dirtyArea = this->dirtyArea.unite(area);
    } else {
        this->allDirty = true;
        this->dirtyArea = Range();
    }
}

void RenderedPart::dropDirtyTiles() {
    const int size = tileSizeOf(this->mask);
    if (this->allDirty) {
        this->columns = (this->mask.getPixelWidth() + size - 1) / size;
        const int rows = (this->mask.getPixelHeight() + size - 1) / size;
        this->tiles.assign(static_cast<size_t>(this->columns) * static_cast<size_t>(rows), {});
    } else if (this->dirtyArea.isValid()) {
        const auto dirty = pixelsUnder(this->mask, this->dirtyArea, 2);
        for (int y = dirty.y0 / size; y * size < dirty.y1; ++y) {
            for (int x = dirty.x0 / size; x * size < dirty.x1; ++x) {
                this->tiles[static_cast<size_t>(y) * this->columns + x].reset();
            }
        }
    }
    this->allDirty = false;
    this->dirtyArea = Range();
}

auto RenderedPart::copyTile(int px, int py, int width, int height) const -> xoj::util::GObjectSPtr<GdkTexture> {
    cairo_surface_t* surface = this->mask.getSurface();
    const auto srcStride = static_cast<size_t>(cairo_image_surface_get_stride(surface));
    const uint8_t* src =
            cairo_image_surface_get_data(surface) + static_cast<size_t>(py) * srcStride + static_cast<size_t>(px) * 4U;
    const size_t stride = static_cast<size_t>(width) * 4U;
    const size_t size = stride * static_cast<size_t>(height);
    auto* copy = static_cast<uint8_t*>(g_malloc(size));
    for (size_t y = 0; y < static_cast<size_t>(height); ++y) {
        std::memcpy(copy + y * stride, src + y * srcStride, stride);
    }
    auto* bytes = g_bytes_new_take(copy, size);
    xoj::util::GObjectSPtr<GdkTexture> texture{gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride),
                                               xoj::util::adopt};
    g_bytes_unref(bytes);
    return texture;
}

auto RenderedPart::collectTiles(double zoom, const Range& area, bool copyMissing, std::vector<PageTextureTile>& out)
        -> Copied {
    xoj_assert(isInitialized());
    Copied copied;
    cairo_surface_t* surface = this->mask.getSurface();
    if (cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE ||
        cairo_image_surface_get_format(surface) != CAIRO_FORMAT_ARGB32 || !cairo_image_surface_get_data(surface)) {
        return copied;
    }
    cairo_surface_flush(surface);
    dropDirtyTiles();
    if (!area.isValid()) {
        return copied;
    }

    const int size = tileSizeOf(this->mask);
    const int scale = scaleOf(this->mask);
    const double toLayout = zoom / (this->mask.getZoom() * static_cast<double>(scale));
    const auto needed = pixelsUnder(this->mask, area, 0);
    for (int py = needed.y0 / size * size; py < needed.y1; py += size) {
        const int height = std::min(size, this->mask.getPixelHeight() - py);
        for (int px = needed.x0 / size * size; px < needed.x1; px += size) {
            const int width = std::min(size, this->mask.getPixelWidth() - px);
            auto& tile = this->tiles[static_cast<size_t>(py / size) * this->columns + px / size];
            if (!tile) {
                if (!copyMissing) {
                    continue;
                }
                tile = copyTile(px, py, width, height);
                ++copied.tiles;
                copied.pixels += static_cast<gint64>(width) * height;
            }
            out.push_back({(this->mask.getXOffset() * scale + px) * toLayout,
                           (this->mask.getYOffset() * scale + py) * toLayout, width * toLayout, height * toLayout,
                           tile.get()});
        }
    }
    return copied;
}

size_t RenderedPart::getTextureBytes() const {
    size_t bytes = 0;
    for (const auto& tile: this->tiles) {
        if (tile) {
            bytes += static_cast<size_t>(gdk_texture_get_width(tile.get())) *
                     static_cast<size_t>(gdk_texture_get_height(tile.get())) * 4U;
        }
    }
    return bytes;
}
