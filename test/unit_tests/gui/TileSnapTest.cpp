#include <algorithm>
#include <cmath>
#include <vector>

#include <gtest/gtest.h>

#include "gui/widgets/TileSnap.h"

namespace {

/// Mirrors XojPageView::syncAndCollectTextureTiles: a page buffer cut in tileDev wide squares, placed at the page
/// origin
struct Layout {
    double originX;
    double zoom;
    double bufZoom;
    int bufDpi;
    int bufW;
    int tileDev;
};

}  // namespace

TEST(TileSnap, edgesAreOnTheDevicePixelGrid) {
    for (double scale: {1.0, 1.25, 1.5, 2.0}) {
        for (double v: {0.0, 0.3, 17.49, 590.5, 1234.567}) {
            const double snapped = xoj::view::snapToDevicePixel(v, scale);
            EXPECT_NEAR(snapped * scale, std::round(snapped * scale), 1e-9);
            EXPECT_LE(std::abs(snapped - v), 0.5 / scale + 1e-9);
        }
    }
}

TEST(TileSnap, neighbouringTilesAbutWithoutGapOrOverlap) {
    // Fractional zooms, scroll offsets and a buffer rendered at another zoom than the one displayed
    const std::vector<Layout> layouts = {
            {-12.37, 1.0, 1.0, 1, 3000, 512}, {0.0, 1.37, 1.0, 1, 3001, 512},   {5.123, 0.83, 0.83, 1, 1777, 512},
            {-0.5, 1.5, 1.37, 2, 2048, 512},  {101.7, 2.31, 2.0, 2, 4099, 512}, {-33.333, 0.71, 1.0, 1, 999, 512},
    };
    for (const auto& l: layouts) {
        const double devToLogical = l.zoom / (l.bufZoom * l.bufDpi);
        for (double surfaceScale: {1.0, 1.25, 2.0}) {
            double prevRight = 0;
            bool first = true;
            for (int px = 0; px < l.bufW; px += l.tileDev) {
                const int pw = std::min(l.tileDev, l.bufW - px);
                const auto r =
                        xoj::view::snapTileRect(l.originX + px * devToLogical, 0, pw * devToLogical, 10, surfaceScale);
                EXPECT_GT(r.width, 0.0);
                if (!first) {
                    // Bit-identical: any difference is a sub-pixel gap (seam) or overlap (double blended line)
                    EXPECT_EQ(prevRight, r.x) << "zoom " << l.zoom << " scale " << surfaceScale << " px " << px;
                }
                prevRight = r.x + r.width;
                first = false;
            }
        }
    }
}

TEST(TileSnap, edgesAreOnTheSurfaceGridWhenTheWidgetIsOffset) {
    // A widget at an integer logical position can start between two device pixels on a fractional scale: the canvas
    // below a 54 px header bar starts at device pixel 67.5 on a 1.25 surface. Its tiles must snap to the surface's
    // grid, not to one that starts at the widget's origin.
    for (double scale: {1.0, 1.25, 1.5, 1.75, 2.0}) {
        for (double offset: {0.0, 54.0, 101.0, 253.0}) {
            for (double v: {0.0, 0.3, 17.49, 256.0, 590.5, 1234.567}) {
                const double snapped = xoj::view::snapToDevicePixel(v, scale, offset);
                const double device = (snapped + offset) * scale;
                EXPECT_NEAR(device, std::round(device), 1e-6) << "scale " << scale << " offset " << offset;
                EXPECT_LE(std::abs(snapped - v), 0.5 / scale + 1e-9);
            }
        }
    }
    // The widget-relative grid (no offset) is off by half a device pixel there: every tile edge would be antialiased
    const double unaware = xoj::view::snapToDevicePixel(256.0, 1.25);
    const double device = (unaware + 54.0) * 1.25;
    EXPECT_NEAR(device - std::floor(device), 0.5, 1e-9);
}

TEST(TileSnap, offsetGridKeepsNeighboursAbutting) {
    const xoj::view::DeviceGrid grid{1.25, 0.0, 54.0};
    const double devToLogical = 1.0 / 2.0;  // a buffer rendered at the widget scale factor (2) shown at 1.25
    double prevBottom = 0;
    for (int py = 0; py < 4000; py += 512) {
        const auto r = xoj::view::snapTileRect(3.7, -12.3 + py * devToLogical, 256, 512 * devToLogical, grid);
        EXPECT_GT(r.height, 0.0);
        if (py) {
            // Both edges come from the same snapped value: only floating point noise of y + (y1 - y) remains
            EXPECT_NEAR(prevBottom, r.y, 1e-9) << "py " << py;
        }
        const double top = (r.y + grid.offsetY) * grid.scale;
        const double bottom = (r.y + r.height + grid.offsetY) * grid.scale;
        EXPECT_NEAR(top, std::round(top), 1e-6);
        EXPECT_NEAR(bottom, std::round(bottom), 1e-6);
        prevBottom = r.y + r.height;
    }
}
