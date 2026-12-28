/*
 * Xournal++
 *
 * A dashed stroke with pressure: how many dashes it gets, also if a damaged file puts a point far away
 *
 * @license GNU GPLv2 or later
 */

#include <limits>
#include <memory>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/Point.h"
#include "model/StrokeContour.h"

namespace {
struct Drawn {
    int pieces = 0;  ///< Closed pieces of the outline: one for each dash
    int size = 0;    ///< Size of the whole outline
    double offset = 0;
};

Drawn draw(const std::vector<Point>& points, const std::vector<double>& dashes) {
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
            cairo_image_surface_create(CAIRO_FORMAT_A8, 10, 10), cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> cr(cairo_create(surface.get()), cairo_destroy);
    Drawn result;
    result.offset = xoj::view::StrokeContourDashes(points, dashes).addToCairo(cr.get(), 0);
    std::unique_ptr<cairo_path_t, decltype(&cairo_path_destroy)> path(cairo_copy_path(cr.get()), cairo_path_destroy);
    result.size = path->num_data;
    for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
        result.pieces += path->data[i].header.type == CAIRO_PATH_CLOSE_PATH;
    }
    return result;
}
}  // namespace

TEST(StrokeDashes, aLineGetsAllItsDashes) {
    // 6 on, 3 off: a dash starts at 0, 9, ..., 99 and 104 is within the last gap
    const auto drawn = draw({{0, 0, 2}, {50, 0, 2}, {104.9, 0, 2}}, {6, 3});
    EXPECT_EQ(drawn.pieces, 12);
    EXPECT_NEAR(drawn.offset, 104.9, 1e-9);
}

TEST(StrokeDashes, aVeryLongStrokeOfFineDotsKeepsThem) {
    // 20,000 points, about as many dashes as a page can hold
    std::vector<Point> points;
    for (int i = 0; i < 20000; ++i) {
        points.emplace_back(i % 2 ? 3. : 0., 0., 1.);
    }
    EXPECT_NEAR(draw(points, {0.5, 1}).pieces, 39998, 2);
}

/// Each dash needs memory: without a limit such a stroke took all that the computer has
TEST(StrokeDashes, aPointFarAwayNeedsNoEndlessDashes) {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const double far: {1e9, -1e9, 1e100, 1.7e308, inf, -inf, nan}) {
        SCOPED_TRACE(far);
        EXPECT_LT(draw({{0, 0, 2}, {50, 0, 2}, {far, 0, 2}}, {6, 3}).size, 100);
        EXPECT_LT(draw({{0, 0, 2}, {0, far, 2}, {50, 0, 2}}, {6, 3}).size, 100);
        EXPECT_LT(draw({{0, 0, 2}, {far, far, 2}}, {0.01, 0}).size, 100);
    }
}
