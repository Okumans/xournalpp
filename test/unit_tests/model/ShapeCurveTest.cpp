#include <algorithm>  // for min, max
#include <cmath>      // for atan2, isfinite, abs, hypot, sqrt
#include <optional>   // for nullopt
#include <vector>     // for vector

#include <gtest/gtest.h>

#include "model/ShapeGeometry.h"
#include "model/ShapeTypes.h"

using namespace xoj::shape;

namespace {
double cross(P a, P b) { return a.x * b.y - a.y * b.x; }
double dot(P a, P b) { return a.x * b.x + a.y * b.y; }
double len(P v) { return std::hypot(v.x, v.y); }
}  // namespace

TEST(ShapeCurve, PathModeStringRoundTrip) {
    EXPECT_EQ(toString(PathMode::Sharp), "sharp");
    EXPECT_EQ(toString(PathMode::Curved), "curved");
    EXPECT_EQ(pathModeFromString("sharp"), PathMode::Sharp);
    EXPECT_EQ(pathModeFromString("curved"), PathMode::Curved);
    EXPECT_EQ(pathModeFromString("bogus"), std::nullopt);
}

TEST(ShapeCurve, TwoPointsProducesExactStraightLine) {
    const std::vector<P> pts{{10, 20}, {110, 70}};
    const auto segs = catmullRomSegments(pts);
    ASSERT_EQ(segs.size(), 1U);
    EXPECT_NEAR(segs[0].p0.x, 10.0, 1e-9);
    EXPECT_NEAR(segs[0].p0.y, 20.0, 1e-9);
    EXPECT_NEAR(segs[0].p3.x, 110.0, 1e-9);
    EXPECT_NEAR(segs[0].p3.y, 70.0, 1e-9);
    // Control points lie on the segment
    for (double t: {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const P p = evalCubicBezier(segs[0], t);
        EXPECT_NEAR(p.x, 10.0 + 100.0 * t, 1e-9);
        EXPECT_NEAR(p.y, 20.0 + 50.0 * t, 1e-9);
    }
    EXPECT_EQ(cubicBezierMidpoint(segs[0]), evalCubicBezier(segs[0], 0.5));
    EXPECT_TRUE(catmullRomSegments({}).empty());
    EXPECT_TRUE(catmullRomSegments({{0, 0}}).empty());
}

TEST(ShapeCurve, InterpolatesEveryKnotAndIsC1Continuous) {
    const std::vector<P> pts{{0, 0}, {50, 80}, {140, 20}, {220, 90}, {300, 10}};
    const auto segs = catmullRomSegments(pts);
    ASSERT_EQ(segs.size(), pts.size() - 1);

    for (size_t i = 0; i < segs.size(); ++i) {
        const P start = evalCubicBezier(segs[i], 0.0);
        const P end = evalCubicBezier(segs[i], 1.0);
        EXPECT_NEAR(start.x, pts[i].x, 1e-9);
        EXPECT_NEAR(start.y, pts[i].y, 1e-9);
        EXPECT_NEAR(end.x, pts[i + 1].x, 1e-9);
        EXPECT_NEAR(end.y, pts[i + 1].y, 1e-9);
    }

    // Check centripetal knot-parameter C1 derivative continuity across every interior knot
    for (size_t i = 0; i + 1 < segs.size(); ++i) {
        const double tLeft = std::sqrt(pts[i].distance(pts[i + 1]));
        const double tRight = std::sqrt(pts[i + 1].distance(pts[i + 2]));
        ASSERT_GT(tLeft, 1e-9);
        ASSERT_GT(tRight, 1e-9);
        const P leftDeriv = (segs[i].p3 - segs[i].c2) / tLeft;
        const P rightDeriv = (segs[i + 1].c1 - segs[i + 1].p0) / tRight;
        EXPECT_NEAR(leftDeriv.x, rightDeriv.x, 1e-9);
        EXPECT_NEAR(leftDeriv.y, rightDeriv.y, 1e-9);
    }
}

TEST(ShapeCurve, CollinearPointsStayCollinear) {
    const std::vector<P> pts{{0, 0}, {30, 15}, {120, 60}, {140, 70}};
    const auto segs = catmullRomSegments(pts);
    const P lineDir = pts.back() - pts.front();
    const double lineLen = len(lineDir);
    for (const auto& seg: segs) {
        for (const P& q: {seg.p0, seg.c1, seg.c2, seg.p3}) {
            EXPECT_NEAR(cross(q - pts.front(), lineDir) / lineLen, 0.0, 1e-9);
        }
    }
}

TEST(ShapeCurve, DegenerateAndDuplicatePointsAreFiniteAndSafe) {
    const std::vector<P> pts{{0, 0}, {0, 0}, {50, 50}, {50.00000001, 50}, {100, 0}};
    const auto segs = catmullRomSegments(pts);
    ASSERT_EQ(segs.size(), pts.size() - 1);
    for (const auto& seg: segs) {
        for (const P& q: {seg.p0, seg.c1, seg.c2, seg.p3}) {
            EXPECT_TRUE(std::isfinite(q.x));
            EXPECT_TRUE(std::isfinite(q.y));
        }
        const auto flat = flattenCubicBezier(seg);
        EXPECT_GE(flat.size(), 2U);
        for (const P& q: flat) {
            EXPECT_TRUE(std::isfinite(q.x));
            EXPECT_TRUE(std::isfinite(q.y));
        }
    }
    const auto outline = linearOutline(pts, ArrowHead::Arrow, ArrowHead::Arrow, 2.0, PathMode::Curved);
    ASSERT_EQ(outline.size(), 3U);
    for (const auto& path: outline) {
        for (const P& q: path.pts) {
            EXPECT_TRUE(std::isfinite(q.x));
            EXPECT_TRUE(std::isfinite(q.y));
        }
    }
    // Duplicate leading points trigger tangentAngle's fallback: start arrow still points outward along (-50, -50)
    auto arrowDir = [](const OutlinePath& head) {
        const P wingMid = (head.pts[0] + head.pts[2]) * 0.5;
        return head.pts[1] - wingMid;
    };
    const P startFallback = arrowDir(outline[1]);
    const P expectedStartDir = pts[0] - pts[2];
    EXPECT_NEAR(cross(startFallback, expectedStartDir) / (len(startFallback) * len(expectedStartDir)), 0.0, 1e-9);
    EXPECT_GT(dot(startFallback, expectedStartDir), 0.0);
}

TEST(ShapeCurve, CurvedOutlineArrowTangentsMatchBezierAndEncloseCrest) {
    const std::vector<P> pts{{0, 100}, {100, 0}, {200, 100}};
    const auto segs = catmullRomSegments(pts);
    ASSERT_EQ(segs.size(), 2U);

    const auto curved = linearOutline(pts, ArrowHead::Bar, ArrowHead::Bar, 2.0, PathMode::Curved);
    ASSERT_EQ(curved.size(), 3U);
    const auto sharp = linearOutline(pts, ArrowHead::Bar, ArrowHead::Bar, 2.0, PathMode::Sharp);
    ASSERT_EQ(sharp.size(), 3U);

    // Flattened curved body has more points than sharp polyline
    EXPECT_GT(curved[0].pts.size(), sharp[0].pts.size());

    // Bar head is perpendicular to the tangent at the tip
    auto barDir = [](const OutlinePath& bar) { return bar.pts[1] - bar.pts[0]; };
    const P startTangent = segs.front().p0 - segs.front().c1;
    const P endTangent = segs.back().p3 - segs.back().c2;
    EXPECT_NEAR(dot(barDir(curved[1]), startTangent) / (len(barDir(curved[1])) * len(startTangent)), 0.0, 1e-9);
    EXPECT_NEAR(dot(barDir(curved[2]), endTangent) / (len(barDir(curved[2])) * len(endTangent)), 0.0, 1e-9);

    // Arrow head verifies tangent sign (not just perpendicularity)
    const auto curvedArrows = linearOutline(pts, ArrowHead::Arrow, ArrowHead::Arrow, 2.0, PathMode::Curved);
    ASSERT_EQ(curvedArrows.size(), 3U);
    auto arrowDir = [](const OutlinePath& head) {
        const P wingMid = (head.pts[0] + head.pts[2]) * 0.5;
        return head.pts[1] - wingMid;
    };
    const P startArrowDir = arrowDir(curvedArrows[1]);
    const P endArrowDir = arrowDir(curvedArrows[2]);
    EXPECT_NEAR(cross(startArrowDir, startTangent) / (len(startArrowDir) * len(startTangent)), 0.0, 1e-9);
    EXPECT_GT(dot(startArrowDir, startTangent), 0.0);
    EXPECT_NEAR(cross(endArrowDir, endTangent) / (len(endArrowDir) * len(endTangent)), 0.0, 1e-9);
    EXPECT_GT(dot(endArrowDir, endTangent), 0.0);

    // Bézier end tangents differ from the overall straight chord between endpoints
    const P overallChord = pts.front() - pts.back();
    EXPECT_GT(std::abs(cross(startTangent, overallChord)) / (len(startTangent) * len(overallChord)), 0.5);
    EXPECT_GT(std::abs(cross(endTangent, overallChord)) / (len(endTangent) * len(overallChord)), 0.5);

    // Bounds of flattened body enclose the Bézier midpoint of both segments within the flattening tolerance (0.25)
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    for (const P& p: curved[0].pts) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    for (const auto& seg: segs) {
        const P mid = cubicBezierMidpoint(seg);
        EXPECT_GE(mid.x, minX - 0.25);
        EXPECT_LE(mid.x, maxX + 0.25);
        EXPECT_GE(mid.y, minY - 0.25);
        EXPECT_LE(mid.y, maxY + 0.25);
    }
}
