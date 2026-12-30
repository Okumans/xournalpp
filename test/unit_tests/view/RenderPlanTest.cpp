/*
 * Xournal++
 *
 * How much of a page is rendered: bounded by what is visible, whatever the zoom
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>

#include <gtest/gtest.h>

#include "util/Range.h"
#include "view/RenderPlan.h"

using namespace xoj::view;

namespace {
constexpr double WIDTH = 1400;
constexpr double HEIGHT = 900;
const Range A4(0, 0, 595, 842);

/// The visible area of a canvas with its upper left corner at (x, y) of the page
Range canvasAt(double x, double y, double zoom) { return {x, y, x + WIDTH / zoom, y + HEIGHT / zoom}; }

double pixels(const RenderTarget& t) {
    return t.part.getWidth() * t.part.getHeight() * t.zoom * t.zoom * t.dpiScale * t.dpiScale;
}
}  // namespace

TEST(RenderPlan, thePixelsAreBoundedByTheVisibleAreaAndNotByTheZoom) {
    for (int scale: {1, 2}) {
        const double withMargins = (WIDTH + 2 * PART_MARGIN) * (HEIGHT + 2 * PART_MARGIN) * scale * scale;
        const double most = std::max(WHOLE_PAGE_PIXELS, 2 * withMargins);
        for (double zoom: {0.5, 1.0, 1.33, 2.0, 3.0, 5.0, 7.0, 9.33, 40.0}) {
            for (double y = -200; y < 900; y += 37) {
                for (double x: {-50.0, 0.0, 300.0, 590.0}) {
                    EXPECT_LE(pixels(planRender(A4, zoom, scale, canvasAt(x, y, zoom))), most * 1.0001)
                            << "zoom " << zoom << " scale " << scale << " at " << x << ", " << y;
                }
            }
        }
    }
}

TEST(RenderPlan, aPageAtUsualZoomIsRenderedAsAWhole) {
    for (double zoom: {0.3, 1.0, 1.33, 2.0}) {
        for (double y: {-5000.0, 0.0, 400.0, 5000.0}) {
            const auto target = planRender(A4, zoom, 1, canvasAt(0, y, zoom));
            EXPECT_TRUE(target.whole);
            EXPECT_TRUE(coversArea(target.part, A4));
        }
    }
    // Also without knowing what is visible
    EXPECT_TRUE(planRender(A4, 1.0, 1, Range()).whole);
}

TEST(RenderPlan, aPartCoversWhatIsVisibleOfThePageAndNothingOutsideOfIt) {
    constexpr double ZOOM = 9.33;
    for (double y = -100; y < 850; y += 23) {
        for (double x = -100; x < 600; x += 41) {
            const Range canvas = canvasAt(x, y, ZOOM);
            const auto target = planRender(A4, ZOOM, 2, canvas);
            EXPECT_TRUE(coversArea(target.part, canvas.intersect(A4)));
            EXPECT_TRUE(!target.part.isValid() || coversArea(A4, target.part));
            EXPECT_TRUE(isPartSufficient(target.part, A4, ZOOM, canvas));
        }
    }
}

TEST(RenderPlan, aPageFarFromTheVisibleAreaHasNoPart) {
    const auto target = planRender(A4, 9.33, 1, canvasAt(0, 1000, 9.33));
    EXPECT_FALSE(target.whole);
    EXPECT_FALSE(target.part.isValid());
    EXPECT_TRUE(isPartSufficient(target.part, A4, 9.33, canvasAt(0, 1000, 9.33)));
    EXPECT_FALSE(planRender(A4, 9.33, 1, Range()).part.isValid());
}

TEST(RenderPlan, aNewPartIsWantedBeforeTheEndOfThePresentOneIsSeen) {
    constexpr double ZOOM = 9.33;
    const Range before = canvasAt(200, 300, ZOOM);
    const auto target = planRender(A4, ZOOM, 1, before);
    const double step = 50 / ZOOM;
    bool wanted = false;
    for (int i = 0; i < 12; ++i) {
        const Range now = canvasAt(200, 300 + i * step, ZOOM);
        if (!isPartSufficient(target.part, A4, ZOOM, now)) {
            wanted = true;
            EXPECT_GT(i, 5) << "a render for every small step";
            EXPECT_TRUE(coversArea(target.part, now)) << "what is visible is not rendered yet";
            break;
        }
    }
    EXPECT_TRUE(wanted);
}
