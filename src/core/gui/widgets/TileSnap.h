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

/**
 * The device pixel grid, as seen from a widget: `scale` device pixels per logical unit, and the widget's origin at
 * (`offsetX`, `offsetY`) logical units from the origin of the surface it is drawn on. With a fractional scale an
 * integer widget position can still fall between two device pixels (a widget at x = 101 on a 1.5 surface starts at
 * device pixel 151.5), so the offset matters as much as the scale.
 */
struct DeviceGrid {
    double scale = 1.0;
    double offsetX = 0.0;
    double offsetY = 0.0;
};

/// A rectangle in widget (logical) coordinates whose four edges lie on the device pixel grid.
struct SnappedTileRect {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

/**
 * @brief Snap a coordinate to the device pixel grid
 * @param v Coordinate in logical units, relative to the widget
 * @param scale Device pixels per logical unit
 * @param offset Logical position of the widget's origin on the surface, along the same axis
 *
 * Deterministic and monotonic, so two tiles that meet at the same edge value always snap it to the same pixel. The tiny
 * bias keeps values that only differ by floating point noise around a .5 tie on the same side.
 */
inline double snapToDevicePixel(double v, double scale, double offset = 0.0) {
    return std::floor((v + offset) * scale + 0.5 + 1e-6) / scale - offset;
}

/**
 * @brief Snap a tile to the device pixel grid, by its edges
 *
 * Tiles of a page are laid out at fractional logical positions (non integer zoom, scroll offset, buffer scale differing
 * from the surface scale). Drawn as-is, the shared edge of two neighbours is antialiased: each covers only part of the
 * pixel and the background shows through as a faint line. Snapping every edge (instead of the origin and the size
 * separately) makes neighbours abut exactly.
 */
inline SnappedTileRect snapTileRect(double x, double y, double width, double height, const DeviceGrid& grid) {
    const double x0 = snapToDevicePixel(x, grid.scale, grid.offsetX);
    const double y0 = snapToDevicePixel(y, grid.scale, grid.offsetY);
    const double x1 = snapToDevicePixel(x + width, grid.scale, grid.offsetX);
    const double y1 = snapToDevicePixel(y + height, grid.scale, grid.offsetY);
    return {x0, y0, x1 - x0, y1 - y0};
}

/// snapTileRect() for a widget whose origin is on the device pixel grid
inline SnappedTileRect snapTileRect(double x, double y, double width, double height, double scale) {
    return snapTileRect(x, y, width, height, DeviceGrid{scale, 0.0, 0.0});
}

}  // namespace xoj::view
