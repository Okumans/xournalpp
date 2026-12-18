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
