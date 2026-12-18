/*
 * Xournal++
 *
 * Pixel snapping of the texture tiles a page is split into
 *
 * @licence GPL-2.0-or-later
 */

#pragma once

#include <cmath>

namespace xoj::view {

/// A rectangle in widget (logical) coordinates whose four edges lie on the device pixel grid.
struct SnappedTileRect {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

/**
 * @brief Snap a coordinate to the device pixel grid
 * @param v Coordinate in logical units
 * @param scale Device pixels per logical unit
 *
 * Deterministic and monotonic, so two tiles that meet at the same edge value always snap it to the same pixel. The tiny
 * bias keeps values that only differ by floating point noise around a .5 tie on the same side.
 */
inline double snapToDevicePixel(double v, double scale) { return std::floor(v * scale + 0.5 + 1e-6) / scale; }

/**
 * @brief Snap a tile to the device pixel grid, by its edges
 *
 * Tiles of a page are laid out at fractional logical positions (non integer zoom, scroll offset, buffer scale differing
 * from the surface scale). Drawn as-is, the shared edge of two neighbours is antialiased: each covers only part of the
 * pixel and the background shows through as a faint line. Snapping every edge (instead of the origin and the size
 * separately) makes neighbours abut exactly.
 */
inline SnappedTileRect snapTileRect(double x, double y, double width, double height, double scale) {
    const double x0 = snapToDevicePixel(x, scale);
    const double y0 = snapToDevicePixel(y, scale);
    const double x1 = snapToDevicePixel(x + width, scale);
    const double y1 = snapToDevicePixel(y + height, scale);
    return {x0, y0, x1 - x0, y1 - y0};
}

}  // namespace xoj::view
