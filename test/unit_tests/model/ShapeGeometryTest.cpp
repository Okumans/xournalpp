#include <algorithm>  // for all_of
#include <cmath>      // for pow
#include <set>        // for set

#include <gtest/gtest.h>

#include "model/ShapeGeometry.h"
#include "model/ShapeTypes.h"

using namespace xoj::shape;

TEST(ShapeGeometry, RectangleSharpHasFourCornersAtFrame) {
    auto o = closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, ShapeCorners::Sharp);
    ASSERT_EQ(o.pts.size(), 4u);
    EXPECT_TRUE(o.closed);
    EXPECT_TRUE(o.fillable);
    EXPECT_NEAR(o.pts[0].x, 80, 1e-9);
    EXPECT_NEAR(o.pts[0].y, 40, 1e-9);
    EXPECT_NEAR(o.pts[2].x, 120, 1e-9);
    EXPECT_NEAR(o.pts[2].y, 60, 1e-9);
}

TEST(ShapeGeometry, RoundRectangleStaysInsideFrame) {
    auto o = closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, ShapeCorners::Round);
    EXPECT_GT(o.pts.size(), 4u);
    for (auto& p: o.pts) {
        EXPECT_GE(p.x, 80 - 1e-9);
        EXPECT_LE(p.x, 120 + 1e-9);
        EXPECT_GE(p.y, 40 - 1e-9);
        EXPECT_LE(p.y, 60 + 1e-9);
    }
}

TEST(ShapeGeometry, DiamondVerticesAreEdgeMidpoints) {
    auto o = closedOutline(ShapeKind::Diamond, {{100, 50}, 40, 20, 0}, ShapeCorners::Sharp);
    ASSERT_EQ(o.pts.size(), 4u);
    const P expected[4] = {{100, 40}, {120, 50}, {100, 60}, {80, 50}};
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(o.pts[i].x, expected[i].x, 1e-9);
        EXPECT_NEAR(o.pts[i].y, expected[i].y, 1e-9);
    }
}

TEST(ShapeGeometry, EllipsePointsLieOnEllipse) {
    auto o = closedOutline(ShapeKind::Ellipse, {{100, 50}, 40, 20, 0}, ShapeCorners::Round);
    EXPECT_GE(o.pts.size(), 32u);
    for (auto& p: o.pts) {
        EXPECT_NEAR(std::pow((p.x - 100) / 20, 2) + std::pow((p.y - 50) / 10, 2), 1.0, 1e-6);
    }
}

TEST(ShapeGeometry, RotatedFrameRotatesOutline) {
    auto o = closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, M_PI / 2}, ShapeCorners::Sharp);
    EXPECT_NEAR(o.pts[0].x, 110, 1e-9);
    EXPECT_NEAR(o.pts[0].y, 30, 1e-9);
}

TEST(ShapeGeometry, FitFrameInvertsFrameCorners) {
    Frame f{{3, 4}, 10, 6, 0.7};
    Frame g = fitFrame(frameCorners(f));
    EXPECT_NEAR(g.centre.x, 3, 1e-9);
    EXPECT_NEAR(g.centre.y, 4, 1e-9);
    EXPECT_NEAR(g.width, 10, 1e-9);
    EXPECT_NEAR(g.height, 6, 1e-9);
    EXPECT_NEAR(g.angle, 0.7, 1e-9);
}

TEST(ShapeGeometry, ArrowHasBodyAndOneHead) {
    auto o = linearOutline({{0, 0}, {100, 0}}, ArrowHead::None, ArrowHead::Arrow, 2);
    ASSERT_EQ(o.size(), 2u);
    EXPECT_FALSE(o[0].closed);
    ASSERT_EQ(o[1].pts.size(), 3u);
    EXPECT_NEAR(o[1].pts[1].x, 100, 1e-9);
    EXPECT_NEAR(o[1].pts[1].y, 0, 1e-9);
}

TEST(ShapeGeometry, DoubleArrowHasTwoHeads) {
    auto o = linearOutline({{0, 0}, {100, 0}}, ArrowHead::Arrow, ArrowHead::Arrow, 2);
    ASSERT_EQ(o.size(), 3u);
    EXPECT_NEAR(o[1].pts[1].x, 0, 1e-9);
    EXPECT_NEAR(o[2].pts[1].x, 100, 1e-9);
}

TEST(ShapeGeometry, TriangleAndDotHeadsAreFillable) {
    for (auto h: {ArrowHead::Triangle, ArrowHead::Dot}) {
        auto o = linearOutline({{0, 0}, {100, 0}}, ArrowHead::None, h, 2);
        ASSERT_EQ(o.size(), 2u);
        EXPECT_TRUE(o[1].fillable);
        EXPECT_TRUE(o[1].closed);
    }
    for (auto h: {ArrowHead::Arrow, ArrowHead::Bar}) {
        auto o = linearOutline({{0, 0}, {100, 0}}, ArrowHead::None, h, 2);
        ASSERT_EQ(o.size(), 2u);
        EXPECT_FALSE(o[1].fillable);
    }
}

TEST(ShapeGeometry, DistanceToOutline) {
    std::vector<OutlinePath> r{closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, ShapeCorners::Sharp)};
    EXPECT_NEAR(distanceToOutline(r, {100, 40}), 0, 1e-9);
    EXPECT_NEAR(distanceToOutline(r, {100, 30}), 10, 1e-9);
}

TEST(ShapeGeometry, ContainsPoint) {
    auto r = closedOutline(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, ShapeCorners::Sharp);
    EXPECT_TRUE(containsPoint(r, {100, 50}));
    EXPECT_FALSE(containsPoint(r, {130, 50}));
}

TEST(ShapeTypes, StringRoundTrip) {
    for (auto v: {ShapeKind::Rectangle, ShapeKind::Diamond, ShapeKind::Ellipse, ShapeKind::Line, ShapeKind::Arrow}) {
        EXPECT_EQ(shapeKindFromString(toString(v)), v);
    }
    for (auto v: {ShapeCorners::Sharp, ShapeCorners::Round}) {
        EXPECT_EQ(shapeCornersFromString(toString(v)), v);
    }
    for (auto v: {ArrowHead::None, ArrowHead::Arrow, ArrowHead::Triangle, ArrowHead::Dot, ArrowHead::Bar}) {
        EXPECT_EQ(arrowHeadFromString(toString(v)), v);
    }
    EXPECT_EQ(shapeKindFromString("bogus"), std::nullopt);
    EXPECT_EQ(shapeCornersFromString("bogus"), std::nullopt);
    EXPECT_EQ(arrowHeadFromString("bogus"), std::nullopt);
}

TEST(ShapeTypes, NewShapeIdIsNonZeroAndVaries) {
    std::set<ShapeId> ids;
    for (int i = 0; i < 100; ++i) {
        ShapeId id = newShapeId();
        EXPECT_NE(id, 0u);
        ids.insert(id);
    }
    EXPECT_EQ(ids.size(), 100u);
}
