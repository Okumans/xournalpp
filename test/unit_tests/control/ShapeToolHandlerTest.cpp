/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Placement of a shape drawn with the Shape tool, and the live shapes the pen's shape recogniser produces
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>    // for M_PI, atan2, cos, hypot, sin
#include <memory>   // for unique_ptr
#include <numbers>  // for pi

#include <gtest/gtest.h>

#include "control/interaction/BindCandidate.h"
#include "control/interaction/HitResult.h"
#include "control/shaperecognizer/ShapeRecognizer.h"
#include "control/tools/ShapeToolHandler.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "util/Color.h"

#include "DocumentEdit.h"

using xoj::shape::placeClosed;
using xoj::shape::placeLinear;

TEST(ShapePlacement, ClosedFromCorner) {
    const auto f = placeClosed({{10, 10}, {50, 30}});
    EXPECT_DOUBLE_EQ(f.centre.x, 30);
    EXPECT_DOUBLE_EQ(f.centre.y, 20);
    EXPECT_DOUBLE_EQ(f.width, 40);
    EXPECT_DOUBLE_EQ(f.height, 20);
    EXPECT_DOUBLE_EQ(f.angle, 0);
}

TEST(ShapePlacement, ClosedDraggedUpAndLeft) {
    const auto f = placeClosed({{50, 30}, {10, 10}});
    EXPECT_DOUBLE_EQ(f.centre.x, 30);
    EXPECT_DOUBLE_EQ(f.centre.y, 20);
    EXPECT_DOUBLE_EQ(f.width, 40);
    EXPECT_DOUBLE_EQ(f.height, 20);
}

TEST(ShapePlacement, ShiftMakesSquare) {
    ShapeDrag d{{10, 10}, {50, 30}};
    d.shift = true;
    const auto f = placeClosed(d);
    EXPECT_DOUBLE_EQ(f.width, 40);
    EXPECT_DOUBLE_EQ(f.height, 40);
    EXPECT_DOUBLE_EQ(f.centre.x, 30);
    EXPECT_DOUBLE_EQ(f.centre.y, 30);
}

TEST(ShapePlacement, AltFromCentre) {
    ShapeDrag d{{10, 10}, {50, 30}};
    d.alt = true;
    const auto f = placeClosed(d);
    EXPECT_DOUBLE_EQ(f.centre.x, 10);
    EXPECT_DOUBLE_EQ(f.centre.y, 10);
    EXPECT_DOUBLE_EQ(f.width, 80);
    EXPECT_DOUBLE_EQ(f.height, 40);
}

TEST(ShapePlacement, CtrlFromCentreForClosedShapes) {
    ShapeDrag d{{10, 10}, {50, 30}};
    d.ctrl = true;
    const auto f = placeClosed(d);
    EXPECT_DOUBLE_EQ(f.centre.x, 10);
    EXPECT_DOUBLE_EQ(f.width, 80);
}

TEST(ShapePlacement, LinearFromPress) {
    const auto pts = placeLinear({{0, 0}, {100, 10}});
    EXPECT_DOUBLE_EQ(pts[0].x, 0);
    EXPECT_DOUBLE_EQ(pts[0].y, 0);
    EXPECT_DOUBLE_EQ(pts[1].x, 100);
    EXPECT_DOUBLE_EQ(pts[1].y, 10);
}

TEST(ShapePlacement, LinearShiftSnaps15Degrees) {
    ShapeDrag d{{0, 0}, {100, 10}};  // 5.7 degrees: nearer to 0 than to 15
    d.shift = true;
    const auto pts = placeLinear(d);
    EXPECT_NEAR(pts[1].y, 0, 1e-9);
    EXPECT_GT(pts[1].x, 100);

    d.current = {100, 90};  // 42 degrees: 45
    const auto diag = placeLinear(d);
    EXPECT_NEAR(diag[1].x, diag[1].y, 1e-9);

    d.current = {100, 30};  // 16.7 degrees: 15, not 0 or 45
    const auto shallow = placeLinear(d);
    EXPECT_NEAR(std::atan2(shallow[1].y, shallow[1].x), std::numbers::pi / 12, 1e-9);
    EXPECT_NEAR(std::hypot(shallow[1].x, shallow[1].y), std::hypot(100, 30), 1e-9) << "the length is the pointer's";
}

TEST(ShapePlacement, LinearShiftEveryMultipleOf15IsAFixedPoint) {
    for (int k = -11; k <= 12; ++k) {
        const double a = k * std::numbers::pi / 12;
        ShapeDrag d{{20, 30}, {20 + 90 * std::cos(a), 30 + 90 * std::sin(a)}};
        d.shift = true;
        const auto pts = placeLinear(d);
        EXPECT_NEAR(pts[1].x, d.current.x, 1e-9) << k;
        EXPECT_NEAR(pts[1].y, d.current.y, 1e-9) << k;
    }
}

TEST(ShapePlacement, LinearShiftAndAltSnapAboutThePress) {
    ShapeDrag d{{50, 50}, {150, 62}};
    d.shift = true;
    d.alt = true;
    const auto pts = placeLinear(d);
    EXPECT_NEAR(pts[1].y, 50, 1e-9);
    EXPECT_NEAR(pts[0].x + pts[1].x, 100, 1e-9) << "the start is the mirror of the end about the press";
    EXPECT_NEAR(pts[0].y, 50, 1e-9);
}

TEST(ShapePlacement, LinearAltFromCentre) {
    ShapeDrag d{{50, 50}, {100, 60}};
    d.alt = true;
    const auto pts = placeLinear(d);
    EXPECT_DOUBLE_EQ(pts[0].x, 0);
    EXPECT_DOUBLE_EQ(pts[0].y, 40);
    EXPECT_DOUBLE_EQ(pts[1].x, 100);
    EXPECT_DOUBLE_EQ(pts[1].y, 60);
}

TEST(ShapePlacement, LinearCtrlHasNoEffect) {
    ShapeDrag d{{0, 0}, {100, 10}};
    const auto plain = placeLinear(d);
    d.ctrl = true;
    const auto ctrl = placeLinear(d);
    EXPECT_EQ(plain, ctrl);
}

namespace {
auto penStroke(std::initializer_list<Point> pts) -> Stroke {
    Stroke s;
    s.setToolType(StrokeTool::PEN);
    s.setColor(Color(0xff3333ccU));
    s.setWidth(2.5);
    for (const auto& p: pts) {
        s.addPoint(p);
    }
    return s;
}
}  // namespace

TEST(RecognizedShape, RectangleBecomesARectangleShape) {
    // Corners as the recogniser emits them: closed, any start corner and winding
    auto stroke = penStroke({{60, 20}, {60, 70}, {10, 70}, {10, 20}, {60, 20}});
    stroke.setFill(128);
    auto shape = xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Rectangle, stroke);
    ASSERT_TRUE(shape);
    EXPECT_EQ(shape->getKind(), ShapeKind::Rectangle);
    const auto& f = shape->getFrame();
    EXPECT_NEAR(f.centre.x, 35, 1e-9);
    EXPECT_NEAR(f.centre.y, 45, 1e-9);
    EXPECT_NEAR(f.width, 50, 1e-9);
    EXPECT_NEAR(f.height, 50, 1e-9);
    EXPECT_NEAR(f.angle, 0, 1e-9);
    EXPECT_EQ(shape->getColor(), Color(0xff3333ccU));
    EXPECT_DOUBLE_EQ(shape->getStyle().width, 2.5);
    EXPECT_EQ(shape->getStyle().corners, ShapeCorners::Sharp);
    ASSERT_TRUE(shape->getStyle().fill);
    EXPECT_EQ(shape->getStyle().fill->alpha, 128);
    EXPECT_EQ(shape->getStyle().fill->red, 0x33);
    EXPECT_NE(shape->getId(), 0U);
}

TEST(RecognizedShape, SlantedRectangleKeepsItsAngle) {
    const double a = 0.3, c = std::cos(a), s = std::sin(a);
    const auto corner = [&](double x, double y) { return Point(100 + x * c - y * s, 100 + x * s + y * c); };
    auto stroke = penStroke({corner(-40, -20), corner(40, -20), corner(40, 20), corner(-40, 20), corner(-40, -20)});
    auto shape = xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Rectangle, stroke);
    ASSERT_TRUE(shape);
    const auto& f = shape->getFrame();
    EXPECT_NEAR(f.angle, a, 1e-9);
    EXPECT_NEAR(f.width, 80, 1e-9);
    EXPECT_NEAR(f.height, 40, 1e-9);
    EXPECT_FALSE(shape->getStyle().fill);
}

TEST(RecognizedShape, CircleBecomesAnEllipseShape) {
    Stroke stroke = penStroke({});
    constexpr int n = 30;
    for (int i = 0; i <= n; ++i) {
        stroke.addPoint(Point(50 + 20 * std::cos(2 * M_PI * i / n), 40 + 20 * std::sin(2 * M_PI * i / n)));
    }
    auto shape = xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Circle, stroke);
    ASSERT_TRUE(shape);
    EXPECT_EQ(shape->getKind(), ShapeKind::Ellipse);
    const auto& f = shape->getFrame();
    EXPECT_NEAR(f.centre.x, 50, 1e-9);
    EXPECT_NEAR(f.centre.y, 40, 1e-9);
    EXPECT_NEAR(f.width, 40, 1e-9);
    EXPECT_NEAR(f.height, 40, 1e-9);
}

TEST(RecognizedShape, LineBecomesALineShape) {
    auto stroke = penStroke({{10, 10}, {90, 10}});
    LineStyle dashed;
    dashed.setDashes({6, 3});
    stroke.setLineStyle(dashed);
    auto shape = xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Line, stroke);
    ASSERT_TRUE(shape);
    EXPECT_EQ(shape->getKind(), ShapeKind::Line);
    ASSERT_EQ(shape->getPoints().size(), 2U);
    EXPECT_DOUBLE_EQ(shape->getPoints()[1].x, 90);
    EXPECT_EQ(shape->getStyle().startHead, ArrowHead::None);
    EXPECT_EQ(shape->getStyle().endHead, ArrowHead::None);
    EXPECT_TRUE(shape->getStyle().lineStyle.hasDashes());
}

TEST(RecognizedShape, OtherKindsStayStrokes) {
    auto stroke = penStroke({{10, 10}, {90, 10}, {50, 60}, {10, 10}});
    EXPECT_FALSE(xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Triangle, stroke));
    EXPECT_FALSE(xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::None, stroke));
    EXPECT_FALSE(xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind::Other, stroke));
}

TEST(RecognizedShape, RecogniserReportsTheKind) {
    ShapeRecognizer reco;
    EXPECT_EQ(reco.lastKind(), ShapeRecognizer::RecognizedKind::None);
    Stroke stroke = penStroke({});
    for (int i = 0; i <= 40; ++i) {
        stroke.addPoint(Point(10 + 2 * i, 10));
    }
    auto res = reco.recognizePatterns(&stroke, 5);
    ASSERT_TRUE(res);
    EXPECT_EQ(reco.lastKind(), ShapeRecognizer::RecognizedKind::Line);

    Stroke tiny = penStroke({{0, 0}, {0.1, 0.1}, {0.2, 0.2}});
    EXPECT_FALSE(reco.recognizePatterns(&tiny, 5));
    EXPECT_EQ(reco.lastKind(), ShapeRecognizer::RecognizedKind::None);
}

TEST(ShapeToolHandler, ArrowBindsBothEnds) {
    // Box A centred at (100, 100), 60 x 40 (x in [70, 130], y in [80, 120])
    // Box B centred at (300, 100), 60 x 40 (x in [270, 330], y in [80, 120])
    Layer layer;
    ShapeStyle style;
    style.width = 2.0;
    auto boxAOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    auto boxBOwned = Shape::makeClosed(ShapeKind::Rectangle, {{300, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* boxA = boxAOwned.get();
    const Shape* boxB = boxBOwned.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(boxAOwned));
    layer.addElement(xoj::test::writeTo(layer), std::move(boxBOwned));

    // Press in box A's right border band (x = 128, outline x = 130), drag to 5 px left of box B (x = 265)
    const auto startCand = xoj::interaction::findBindCandidate(layer, 128, 100, 1.0, nullptr, 0, {265, 100});
    ASSERT_TRUE(startCand.has_value());
    EXPECT_EQ(startCand->target, boxA);

    const auto endCand = xoj::interaction::findBindCandidate(layer, 265, 100, 1.0, nullptr, startCand->targetId,
                                                             startCand->targetCentre);
    ASSERT_TRUE(endCand.has_value());
    EXPECT_EQ(endCand->target, boxB);

    const auto startPt = xoj::shape::boundPoint(*startCand->target, endCand->targetCentre, {1, 0});
    const auto endPt = xoj::shape::boundPoint(*endCand->target, startCand->targetCentre, {-1, 0});
    EXPECT_NEAR(startPt.x, 130.0 + xoj::shape::BINDING_GAP + style.width / 2.0, 1e-6);
    EXPECT_NEAR(startPt.y, 100.0, 1e-6);
    EXPECT_NEAR(endPt.x, 270.0 - xoj::shape::BINDING_GAP - style.width / 2.0, 1e-6);
    EXPECT_NEAR(endPt.y, 100.0, 1e-6);
}

TEST(ShapeToolHandler, CtrlSuppressesBinding) {
    // Ctrl is handled by ShapeToolHandler / EndpointDrag suppressing findBindCandidate;
    // verify placeLinear ignores Ctrl and keeps the raw dragged endpoints.
    const ShapeDrag drag{{100, 100}, {265, 100}, false, false, true};
    const auto ends = placeLinear(drag);
    EXPECT_DOUBLE_EQ(ends[0].x, 100.0);
    EXPECT_DOUBLE_EQ(ends[0].y, 100.0);
    EXPECT_DOUBLE_EQ(ends[1].x, 265.0);
    EXPECT_DOUBLE_EQ(ends[1].y, 100.0);
}

TEST(ShapeToolHandler, SameTargetTwiceBindsOnce) {
    Layer layer;
    ShapeStyle style;
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(boxOwned));

    // Press in box A's right border band (x = 128, outline at x = 130)
    const auto startCand = xoj::interaction::findBindCandidate(layer, 128, 100, 1.0, nullptr, 0, {120, 110});
    ASSERT_TRUE(startCand.has_value());
    EXPECT_EQ(startCand->target, box);

    // Passing startCand->targetId as otherEndTarget prevents both ends binding to the same shape
    const auto endCand = xoj::interaction::findBindCandidate(layer, 120, 110, 1.0, nullptr, startCand->targetId,
                                                             startCand->targetCentre);
    EXPECT_FALSE(endCand.has_value());
}

TEST(ShapeToolHandler, StickyTargetAppliesHysteresisRadius) {
    Layer layer;
    ShapeStyle style;
    style.width = 0.0;
    // Box centred at (100, 100), 60 x 40 -> right edge at x = 130
    auto boxOwned = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff000000U), style);
    const Shape* box = boxOwned.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(boxOwned));

    // Distance between BIND_SNAP_PX and BIND_HYSTERESIS_PX from right edge (x = 130)
    const double midDist = 0.5 * (xoj::interaction::BIND_SNAP_PX + xoj::interaction::BIND_HYSTERESIS_PX);
    EXPECT_FALSE(
            xoj::interaction::findBindCandidate(layer, 130.0 + midDist, 100.0, 1.0, nullptr, 0, {0, 100}).has_value());
    const auto sticky =
            xoj::interaction::findBindCandidate(layer, 130.0 + midDist, 100.0, 1.0, nullptr, 0, {0, 100}, box->getId());
    ASSERT_TRUE(sticky.has_value());
    EXPECT_EQ(sticky->targetId, box->getId());

    // Beyond BIND_HYSTERESIS_PX drops even when sticky
    EXPECT_FALSE(xoj::interaction::findBindCandidate(layer, 130.0 + xoj::interaction::BIND_HYSTERESIS_PX + 2.0, 100.0,
                                                     1.0, nullptr, 0, {0, 100}, box->getId())
                         .has_value());
}
