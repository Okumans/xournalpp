/*
 * Xournal++
 *
 * Where the frame and the pin of the chosen object are: beside what they mark, on the page, and inside what is
 * repainted
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/tools/SelectionPin.h"
#include "util/Matrix.h"
#include "util/raii/CairoWrappers.h"

using namespace SelectionPin;
using xoj::util::Matrix;
using P = xoj::util::Point<double>;

namespace {

constexpr double W = 600, H = 800;

Corners box(double x, double y, double w, double h, const Matrix& m = {}) {
    return {m * P{x, y}, m * P{x + w, y}, m * P{x + w, y + h}, m * P{x, y + h}};
}

/// How much of the box the disc of the pin reaches into, across and down
bool hides(const Layout& l, double x, double y, double w, double h) {
    const double dx = std::max({0.0, x - l.pin.x, l.pin.x - (x + w)});
    const double dy = std::max({0.0, y - l.pin.y, l.pin.y - (y + h)});
    return std::hypot(dx, dy) < Metrics::RADIUS;
}

TEST(SelectionPin, sitsOnTheUpperEdgeBesideTheCorner) {
    const Layout l = computeLayout(box(100, 200, 190, 80), W, H);
    EXPECT_EQ(l.frame[0], P(95, 195));
    EXPECT_EQ(l.frame[2], P(295, 285));
    EXPECT_EQ(l.pin, P(95 + Metrics::INSET, 195));
}

TEST(SelectionPin, aSmallObjectIsNotHidden) {
    for (const auto& [w, h]: {std::pair{0., 0.}, {2., 2.}, {30., 200.}, {200., 6.}, {0., 50.}, {50., 0.}}) {
        const Layout l = computeLayout(box(300, 400, w, h), W, H);
        EXPECT_FALSE(hides(l, 300, 400, w, h)) << w << " x " << h;
        EXPECT_NEAR(l.frame[2].x - l.frame[0].x, w + 2 * Metrics::FRAME_GAP, 1e-9);
        EXPECT_NEAR(l.frame[2].y - l.frame[0].y, h + 2 * Metrics::FRAME_GAP, 1e-9);
    }
}

TEST(SelectionPin, staysOnThePageWithItsObject) {
    for (const auto& size: {P{4, 4}, P{100, 60}, P{W, H}}) {
        for (double x: {0.0, (W - size.x) / 2, W - size.x}) {
            for (double y: {0.0, (H - size.y) / 2, H - size.y}) {
                SCOPED_TRACE(testing::Message() << size.x << " at " << x << ", " << y);
                const Layout l = computeLayout(box(x, y, size.x, size.y), W, H);
                EXPECT_GE(l.pin.x, Metrics::RADIUS);
                EXPECT_LE(l.pin.x, W - Metrics::RADIUS);
                EXPECT_GE(l.pin.y, Metrics::RADIUS);
                EXPECT_LE(l.pin.y, H - Metrics::RADIUS);
                if (size.x == 4) {
                    EXPECT_FALSE(hides(l, x, y, size.x, size.y));
                }
            }
        }
    }
    // Dragged off the page, it goes along
    const Layout away = computeLayout(box(-300, 200, 100, 60), W, H);
    EXPECT_LT(away.pin.x, -200);
}

/// Everything it paints lies in what it says, also turned and mirrored
TEST(SelectionPin, paintsWithinItsBounds) {
    const Matrix about = Matrix::TRANSLATION(300, 400);
    const Matrix back = Matrix::TRANSLATION(-300, -400);
    for (const Matrix& m: {Matrix{}, about.rotate(0.6) * back, about.rotate(2.4) * back, about.scale(-1, 1) * back,
                           about.scale(1, 0.01) * back}) {
        for (double size: {1.3, 120.7}) {
            const Layout l = computeLayout(box(300.2, 400.4, size, size, m), W, H);
            const Range r = l.bounds();
            xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 600, 800),
                                                xoj::util::adopt);
            xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
            paint(cr.get(), l, Colors::xopp_cornflowerblue);
            cairo_surface_flush(surface.get());
            const auto* data = cairo_image_surface_get_data(surface.get());
            const int stride = cairo_image_surface_get_stride(surface.get());
            size_t painted = 0, outside = 0;
            for (int y = 0; y < 800; ++y) {
                const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
                for (int x = 0; x < 600; ++x) {
                    if (row[x]) {
                        ++painted;
                        outside += x + 1 < r.minX || x > r.maxX || y + 1 < r.minY || y > r.maxY;
                    }
                }
            }
            EXPECT_GT(painted, 300U);
            EXPECT_EQ(outside, 0U);
        }
    }
}

}  // namespace
