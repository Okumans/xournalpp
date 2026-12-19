/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Click hit-testing of live shapes: screen-pixel tolerance, hollow interior, linear shapes
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>    // for cos, sin
#include <memory>   // for unique_ptr
#include <numbers>  // for pi
#include <vector>   // for vector

#include <gtest/gtest.h>

#include "model/Shape.h"
#include "model/ShapeHitTest.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"

using namespace xoj::shape;
using xoj::interaction::HitKind;

namespace {
ShapeStyle style(double width = 2.0) {
    ShapeStyle st;
    st.width = width;
    st.corners = ShapeCorners::Sharp;
    return st;
}

/// Centre (100, 100), 80 x 40: the top side is the line y = 80, its outer edge y = 79 with a 2 pt stroke
std::unique_ptr<Shape> rect(bool filled = false) {
    ShapeStyle st = style();
    if (filled) {
        st.fill = Color(0x80ff0000U);
    }
    return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
}
constexpr double TOP_EDGE = 79.0;
}  // namespace

TEST(ShapeHitTest, OutlineWithinScreenTolerance) {
    auto s = rect();
    EXPECT_DOUBLE_EQ(HIT_TOLERANCE_PX, 6.0);

    // 5 px off the edge at zoom 1; outside and inside the rectangle
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE + 5, 1.0).kind, HitKind::Outline);
    // 5 px at zoom 2 is 2.5 pt
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 2.5, 2.0).kind, HitKind::Outline);
    // ... and 5 pt would be 10 px
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 5, 2.0).kind, HitKind::None);
    // zoomed out, the page distance grows: 5 px at zoom 0.5 is 10 pt
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 10, 0.5).kind, HitKind::Outline);

    // 8 px: inside the rectangle it is the hollow Interior, outside it is nothing
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE + 8, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 8, 1.0).kind, HitKind::None);
    EXPECT_EQ(hitTest(*s, 400, 400, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, BoundaryIsStrict) {
    auto s = rect();
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 5.99, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*s, 100, TOP_EDGE - 6.0, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, DistanceIsMeasuredFromTheStrokeEdge) {
    auto s = rect();
    auto hit = hitTest(*s, 100, TOP_EDGE - 3, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_NEAR(hit.distance, 3.0, 1e-9);
    // On the stroke itself
    hit = hitTest(*s, 100, 80, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(hit.distance, 0.0);
    // The distance is in page units whatever the zoom
    hit = hitTest(*s, 100, TOP_EDGE - 1, 2.0);
    EXPECT_NEAR(hit.distance, 1.0, 1e-9);
}

TEST(ShapeHitTest, HollowInteriorAndFilled) {
    auto hollow = rect(false);
    auto hit = hitTest(*hollow, 100, 100, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Interior);
    EXPECT_GT(hit.distance, 0.0);

    auto filled = rect(true);
    hit = hitTest(*filled, 100, 100, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(hit.distance, 0.0);
    // The tolerance still applies outside a filled shape
    EXPECT_EQ(hitTest(*filled, 100, TOP_EDGE - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*filled, 100, TOP_EDGE - 8, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, LinearShapes) {
    std::vector<xoj::util::Point<double>> pts{{0, 100}, {200, 100}};
    ShapeStyle st = style();
    st.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, pts, Color(0x000000U), st);

    EXPECT_EQ(hitTest(*arrow, 100, 100, 1.0).kind, HitKind::Outline);
    // 5 px off the body (its edge is at y = 99)
    EXPECT_EQ(hitTest(*arrow, 100, 99 - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*arrow, 100, 101 + 5, 1.0).kind, HitKind::Outline);
    // 10 px off
    EXPECT_EQ(hitTest(*arrow, 100, 99 - 10, 1.0).kind, HitKind::None);
    // Never an Interior hit
    EXPECT_EQ(hitTest(*arrow, 100, 99 - 7, 1.0).kind, HitKind::None);

    // A point on the head's wing: head geometry is part of the outline
    const auto outline = arrow->getOutline();
    ASSERT_GE(outline->size(), 2u);
    const auto& wing = (*outline)[1].pts.front();
    EXPECT_EQ(hitTest(*arrow, wing.x, wing.y, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*arrow, wing.x, wing.y - 12, 1.0).kind, HitKind::None);

    auto line = Shape::makeLinear(ShapeKind::Line, pts, Color(0x000000U), style());
    EXPECT_EQ(hitTest(*line, 50, 100 + 4, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(hitTest(*line, 50, 100 + 10, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, RotatedEllipse) {
    const double angle = std::numbers::pi / 4;
    auto e = Shape::makeClosed(ShapeKind::Ellipse, {{100, 100}, 160, 40, angle}, Color(0x000000U), style());

    // The long axis points down-right: 40 pt along it is well inside, the same step along the other diagonal is
    // outside the 20 pt-high ellipse
    const double c = std::cos(angle), sn = std::sin(angle);
    EXPECT_EQ(hitTest(*e, 100, 100, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(hitTest(*e, 100 + 40 * c, 100 + 40 * sn, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(hitTest(*e, 100 + 40 * c, 100 - 40 * sn, 1.0).kind, HitKind::None);
    // The rotated tip of the long axis is on the outline
    EXPECT_EQ(hitTest(*e, 100 + 80 * c, 100 + 80 * sn, 1.0).kind, HitKind::Outline);
}
