/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Click hit-testing of live shapes: screen-pixel tolerance, hollow interior, linear shapes
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>    // for cos, sin, sqrt
#include <memory>   // for unique_ptr
#include <numbers>  // for pi
#include <vector>   // for vector

#include <gtest/gtest.h>

#include "model/Shape.h"
#include "model/ShapeHitTest.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"
#include "util/Color.h"

using namespace xoj::shape;
using xoj::interaction::Hit;
using xoj::interaction::HitKind;
using xoj::interaction::HitPurpose;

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

std::unique_ptr<Text> label(const char* text, double size) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", size));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(text);
    return t;
}

Hit pick(const Shape& s, double x, double y, double zoom) { return hitTest(s, x, y, zoom, HitPurpose::Pick); }
Hit activate(const Shape& s, double x, double y, double zoom) { return hitTest(s, x, y, zoom, HitPurpose::Activate); }
}  // namespace

TEST(ShapeHitTest, OutlineWithinScreenTolerance) {
    auto s = rect();
    EXPECT_DOUBLE_EQ(HIT_TOLERANCE_PX, 6.0);

    // 5 px off the edge at zoom 1; outside and inside the rectangle
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*s, 100, TOP_EDGE + 5, 1.0).kind, HitKind::Outline);
    // 5 px at zoom 2 is 2.5 pt
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 2.5, 2.0).kind, HitKind::Outline);
    // ... and 5 pt would be 10 px
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 5, 2.0).kind, HitKind::None);
    // zoomed out, the page distance grows: 5 px at zoom 0.5 is 10 pt
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 10, 0.5).kind, HitKind::Outline);

    // 8 px: inside the rectangle it is the hollow Interior (to activate; a click ignores it), outside it is nothing
    EXPECT_EQ(activate(*s, 100, TOP_EDGE + 8, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(pick(*s, 100, TOP_EDGE + 8, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(*s, 100, TOP_EDGE - 8, 1.0).kind, HitKind::None);
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 8, 1.0).kind, HitKind::None);
    EXPECT_EQ(pick(*s, 400, 400, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, BoundaryIsStrict) {
    auto s = rect();
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 5.99, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*s, 100, TOP_EDGE - 6.0, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, DistanceIsMeasuredFromTheStrokeEdge) {
    auto s = rect();
    auto hit = pick(*s, 100, TOP_EDGE - 3, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_NEAR(hit.distance, 3.0, 1e-9);
    // On the stroke itself
    hit = pick(*s, 100, 80, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(hit.distance, 0.0);
    // The distance is in page units whatever the zoom
    hit = pick(*s, 100, TOP_EDGE - 1, 2.0);
    EXPECT_NEAR(hit.distance, 1.0, 1e-9);
}

TEST(ShapeHitTest, HollowInteriorAndFilled) {
    auto hollow = rect(false);
    // The empty centre is never a click hit; a double-click gets Interior
    EXPECT_EQ(pick(*hollow, 100, 100, 1.0).kind, HitKind::None);
    auto hit = activate(*hollow, 100, 100, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Interior);
    EXPECT_GT(hit.distance, 0.0);

    auto filled = rect(true);
    // A fill-only hit ranks at the tolerance: a stroke or an outline hit nearby is closer
    hit = pick(*filled, 100, 100, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(hit.distance, HIT_TOLERANCE_PX);
    EXPECT_DOUBLE_EQ(pick(*filled, 100, 100, 2.0).distance, HIT_TOLERANCE_PX / 2);
    EXPECT_EQ(activate(*filled, 100, 100, 1.0).kind, HitKind::Outline);
    EXPECT_LT(pick(*filled, 100, TOP_EDGE + 2, 1.0).distance, hit.distance);
    // The tolerance still applies outside a filled shape
    EXPECT_EQ(pick(*filled, 100, TOP_EDGE - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*filled, 100, TOP_EDGE - 8, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, LinearShapes) {
    std::vector<xoj::util::Point<double>> pts{{0, 100}, {200, 100}};
    ShapeStyle st = style();
    st.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, pts, Color(0x000000U), st);

    EXPECT_EQ(pick(*arrow, 100, 100, 1.0).kind, HitKind::Outline);
    // 5 px off the body (its edge is at y = 99)
    EXPECT_EQ(pick(*arrow, 100, 99 - 5, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*arrow, 100, 101 + 5, 1.0).kind, HitKind::Outline);
    // 10 px off
    EXPECT_EQ(pick(*arrow, 100, 99 - 10, 1.0).kind, HitKind::None);
    // Never an Interior hit
    EXPECT_EQ(pick(*arrow, 100, 99 - 7, 1.0).kind, HitKind::None);

    // A point on the head's wing: head geometry is part of the outline
    const auto outline = arrow->getOutline();
    ASSERT_GE(outline->size(), 2u);
    const auto& wing = (*outline)[1].pts.front();
    EXPECT_EQ(pick(*arrow, wing.x, wing.y, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*arrow, wing.x, wing.y - 12, 1.0).kind, HitKind::None);

    auto line = Shape::makeLinear(ShapeKind::Line, pts, Color(0x000000U), style());
    EXPECT_EQ(pick(*line, 50, 100 + 4, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*line, 50, 100 + 10, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, RotatedEllipse) {
    const double angle = std::numbers::pi / 4;
    auto e = Shape::makeClosed(ShapeKind::Ellipse, {{100, 100}, 160, 40, angle}, Color(0x000000U), style());

    // The long axis points down-right: 40 pt along it is well inside, the same step along the other diagonal is
    // outside the 20 pt-high ellipse
    const double c = std::cos(angle), sn = std::sin(angle);
    EXPECT_EQ(activate(*e, 100, 100, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(activate(*e, 100 + 40 * c, 100 + 40 * sn, 1.0).kind, HitKind::Interior);
    EXPECT_EQ(pick(*e, 100, 100, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(*e, 100 + 40 * c, 100 - 40 * sn, 1.0).kind, HitKind::None);
    // The rotated tip of the long axis is on the outline
    EXPECT_EQ(pick(*e, 100 + 80 * c, 100 + 80 * sn, 1.0).kind, HitKind::Outline);
}

TEST(ShapeHitTest, InvisibleFillIsHollow) {
    // Fill alpha 0 draws nothing: the shape looks hollow and a click in the centre must not select it
    ShapeStyle st = style();
    st.fill = Color(0x00ff0000U);
    auto zeroAlpha = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_EQ(pick(*zeroAlpha, 100, 100, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(*zeroAlpha, 100, 100, 1.0).kind, HitKind::Interior);

    // The same for a shape with zero opacity as a whole
    st.fill = Color(0xffff0000U);
    st.opacity = 0.0;
    auto invisible = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_EQ(pick(*invisible, 100, 100, 1.0).kind, HitKind::None);

    // A faint but non-zero alpha is a fill
    st.opacity = 1.0;
    st.fill = Color(0x01ff0000U);
    auto faint = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_EQ(pick(*faint, 100, 100, 1.0).kind, HitKind::Outline);
}

TEST(ShapeHitTest, OnlyAnOpaqueFillOccludes) {
    // A front-to-back search stops at an opaque fill, so a stroke hidden behind it cannot be clicked
    ShapeStyle st = style();
    st.fill = Color(0xffff0000U);
    auto opaque = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_TRUE(pick(*opaque, 100, 100, 1.0).occludes);
    // Near the outline the hit is a real outline hit, which does not occlude
    EXPECT_FALSE(pick(*opaque, 100, TOP_EDGE, 1.0).occludes);

    // A translucent fill (or a translucent shape) shows what lies behind it
    st.fill = Color(0x80ff0000U);
    auto translucent = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_FALSE(pick(*translucent, 100, 100, 1.0).occludes);
    st.fill = Color(0xffff0000U);
    st.opacity = 0.5;
    auto faded = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), st);
    EXPECT_FALSE(pick(*faded, 100, 100, 1.0).occludes);
}

TEST(ShapeHitTest, SolidArrowHeadsAreHitInTheMiddle) {
    // A thick triangle head: its middle is more than the tolerance from every edge
    ShapeStyle st = style(1.0);
    st.endHead = ArrowHead::Triangle;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 100}, {200, 100}}, Color(0x000000U), st);
    const auto outline = arrow->getOutline();
    ASSERT_GE(outline->size(), 2u);
    const auto& head = (*outline)[1];
    ASSERT_TRUE(head.fillable && head.closed);
    double cx = 0, cy = 0;
    for (const auto& p: head.pts) {
        cx += p.x / double(head.pts.size());
        cy += p.y / double(head.pts.size());
    }
    // Far from the body and from the head's edges, but inside the head
    const auto hit = pick(*arrow, cx, cy, 1.0);
    EXPECT_EQ(hit.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(hit.distance, 0.0);
    // Just outside the head's tip is not
    EXPECT_EQ(pick(*arrow, 230, 140, 1.0).kind, HitKind::None);

    // The same for a dot head, and with a thick stroke
    st = style(8.0);
    st.startHead = ArrowHead::Dot;
    auto dot = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {300, 100}}, Color(0x000000U), st);
    const auto dotOutline = dot->getOutline();
    ASSERT_GE(dotOutline->size(), 2u);
    ASSERT_TRUE((*dotOutline)[1].fillable);
    double dx = 0, dy = 0;
    for (const auto& p: (*dotOutline)[1].pts) {
        dx += p.x / double((*dotOutline)[1].pts.size());
        dy += p.y / double((*dotOutline)[1].pts.size());
    }
    EXPECT_EQ(pick(*dot, dx, dy, 1.0).kind, HitKind::Outline);
}

TEST(ShapeHitTest, OpenArrowHeadIsNotSolid) {
    // The open head is two wings: it adds no area to the hit, only its stroke
    ShapeStyle st = style(1.0);
    st.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 100}, {200, 100}}, Color(0x000000U), st);
    const auto outline = arrow->getOutline();
    ASSERT_GE(outline->size(), 2u);
    EXPECT_FALSE((*outline)[1].fillable);
    EXPECT_EQ(pick(*arrow, 200 + 10, 100, 1.0).kind, HitKind::None);
}

TEST(ShapeHitTest, DiamondRoundCornersAndRotatedRectangle) {
    // A diamond: the vertices are the middle of the frame's sides, its edges run diagonally
    auto diamond = Shape::makeClosed(ShapeKind::Diamond, {{100, 100}, 80, 40, 0}, Color(0x000000U), style());
    EXPECT_EQ(pick(*diamond, 140, 100, 1.0).kind, HitKind::Outline);  // the right vertex
    EXPECT_EQ(pick(*diamond, 100, 80, 1.0).kind, HitKind::Outline);   // the top vertex
    EXPECT_EQ(pick(*diamond, 100, 100, 1.0).kind, HitKind::None);     // the centre
    EXPECT_EQ(activate(*diamond, 100, 100, 1.0).kind, HitKind::Interior);
    // The frame's corner is far outside the diamond: no hit, and not an Interior either
    EXPECT_EQ(activate(*diamond, 138, 82, 1.0).kind, HitKind::None);
    // 5 px off the middle of the upper-right edge (from (100,80) to (140,100)), perpendicular to it
    const double nx = 20 / std::sqrt(20.0 * 20.0 + 40.0 * 40.0), ny = -40 / std::sqrt(20.0 * 20.0 + 40.0 * 40.0);
    EXPECT_EQ(pick(*diamond, 120 + 5 * nx, 90 + 5 * ny, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*diamond, 120 + 10 * nx, 90 + 10 * ny, 1.0).kind, HitKind::None);

    // Round corners: the outline cuts the corner, so the frame's corner point is not on the shape any more
    ShapeStyle round = style();
    round.corners = ShapeCorners::Round;
    auto rounded = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 200, 200, 0}, Color(0x000000U), round);
    auto sharp = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 200, 200, 0}, Color(0x000000U), style());
    EXPECT_EQ(pick(*sharp, 0, 0, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*rounded, 0, 0, 1.0).kind, HitKind::None);
    EXPECT_EQ(pick(*rounded, 100, -1 - 5, 1.0).kind, HitKind::Outline);  // 5 px above the top side (y = 0)
    EXPECT_EQ(activate(*rounded, 100, 100, 1.0).kind, HitKind::Interior);

    // A rectangle rotated by 30 degrees: its top side now lies along (cos, sin)
    const double angle = std::numbers::pi / 6, c = std::cos(angle), sn = std::sin(angle);
    auto rot = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, angle}, Color(0x000000U), style());
    // The middle of the top side: the centre moved by (0, -20) rotated
    const double mx = 100 + 20 * sn, my = 100 - 20 * c;
    EXPECT_EQ(pick(*rot, mx, my, 1.0).kind, HitKind::Outline);
    // 5 px outside it, along the outward normal (sin, -cos) of the top side
    EXPECT_EQ(pick(*rot, mx + 5 * sn, my - 5 * c, 1.0).kind, HitKind::Outline);
    EXPECT_EQ(pick(*rot, mx + 9 * sn, my - 9 * c, 1.0).kind, HitKind::None);
    // A point well outside the rotated rectangle
    EXPECT_EQ(activate(*rot, 20, 60, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(*rot, 100, 100, 1.0).kind, HitKind::Interior);
}

TEST(ShapeHitTest, ThickStroke) {
    // A 20 pt stroke: the tolerance is measured from its edge, not from its centre line
    auto thick = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0x000000U), style(20.0));
    EXPECT_EQ(pick(*thick, 100, 80 - 9, 1.0).kind, HitKind::Outline);       // on the stroke, outside the line
    EXPECT_EQ(pick(*thick, 100, 80 - 10 - 5, 1.0).kind, HitKind::Outline);  // 5 px beyond the edge
    EXPECT_EQ(pick(*thick, 100, 80 - 10 - 7, 1.0).kind, HitKind::None);
    EXPECT_EQ(pick(*thick, 100, 80 + 10 + 5, 1.0).kind, HitKind::Outline);  // 5 px beyond the inner edge
    EXPECT_EQ(activate(*thick, 100, 100, 1.0).kind, HitKind::Interior);     // the centre is 10 + 10 px from both sides
}

TEST(ShapeHitTest, ZeroSizeShapesDoNotCrash) {
    // The empty shape used by deserialisation
    Shape empty;
    EXPECT_EQ(pick(empty, 500, 500, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(empty, 500, 500, 1.0).kind, HitKind::None);
    EXPECT_NE(activate(empty, 0, 0, 1.0).kind, HitKind::Interior);

    auto point = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 0, 0, 0}, Color(0x000000U), style());
    EXPECT_EQ(pick(*point, 300, 300, 1.0).kind, HitKind::None);
    EXPECT_NE(activate(*point, 100, 100, 1.0).kind, HitKind::Interior);
    EXPECT_NE(activate(*point, 102, 102, 1.0).kind, HitKind::Interior);

    auto flat = Shape::makeClosed(ShapeKind::Ellipse, {{100, 100}, 50, 0, 0}, Color(0x000000U), style());
    EXPECT_EQ(pick(*flat, 100, 300, 1.0).kind, HitKind::None);
    EXPECT_NE(activate(*flat, 100, 100, 1.0).kind, HitKind::Interior);

    auto dotLine = Shape::makeLinear(ShapeKind::Line, {{100, 100}, {100, 100}}, Color(0x000000U), style());
    EXPECT_EQ(pick(*dotLine, 300, 300, 1.0).kind, HitKind::None);
    pick(*dotLine, 100, 100, 1.0);  // no crash
}

TEST(ShapeHitTest, LabelTextPicksTheShape) {
    // A hollow rectangle, 200 x 100 around (200, 200), with a short centred label
    auto box = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 100, 0}, Color(0x000000U), style());
    box->setLabel(label("Hi", 12));
    ASSERT_NE(box->getLabel(), nullptr);
    const auto text = box->getLabel()->getBoundingBox();
    const double tol = HIT_TOLERANCE_PX;
    for (const auto purpose: {HitPurpose::Pick, HitPurpose::Activate}) {
        const Hit onText = hitTest(*box, text.x + 1, text.y + text.height / 2, 1.0, purpose);
        EXPECT_EQ(onText.kind, HitKind::Outline) << "a click on the label text picks the shape";
        EXPECT_DOUBLE_EQ(onText.distance, tol) << "and ranks below a real outline hit nearby";
        EXPECT_FALSE(onText.occludes);
    }
    // The empty inside away from the text still picks nothing
    EXPECT_EQ(pick(*box, 130, 200, 1.0).kind, HitKind::None);
    EXPECT_EQ(activate(*box, 130, 200, 1.0).kind, HitKind::Interior);

    // An arrow whose line is cut around its label: the text picks the arrow, away from the line's midpoint too
    ShapeStyle st = style();
    st.endHead = ArrowHead::Arrow;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 100}, {400, 100}}, Color(0x000000U), st);
    arrow->setLabel(label("A long arrow label", 40));
    ASSERT_NE(arrow->getLabel(), nullptr);
    const auto words = arrow->getLabel()->getBoundingBox();
    ASSERT_LT(words.y + 2, 100 - 1 - tol) << "the press below is beyond the line's tolerance";
    const Hit offMidpoint = pick(*arrow, words.x + 3, words.y + 2, 1.0);
    EXPECT_EQ(offMidpoint.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(offMidpoint.distance, tol);
    EXPECT_EQ(pick(*arrow, words.x - 3, words.y + 2, 1.0).kind, HitKind::None) << "beside the text: nothing";
}

TEST(ShapeHitTest, OpacityZeroIsNotClickable) {
    // A shape with zero opacity draws nothing: its outline, its fill and its label text are never a hit
    ShapeStyle st = style();
    st.fill = Color(0xffff0000U);
    st.opacity = 0.0;
    auto box = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 100, 0}, Color(0x000000U), st);
    box->setLabel(label("Hi", 12));
    ASSERT_NE(box->getLabel(), nullptr);
    const auto text = box->getLabel()->getBoundingBox();
    for (const auto purpose: {HitPurpose::Pick, HitPurpose::Activate}) {
        EXPECT_EQ(hitTest(*box, 200, 150, 1.0, purpose).kind, HitKind::None) << "on the outline";
        EXPECT_EQ(hitTest(*box, 130, 200, 1.0, purpose).kind, HitKind::None) << "in the fill";
        EXPECT_EQ(hitTest(*box, text.x + 1, text.y + text.height / 2, 1.0, purpose).kind, HitKind::None)
                << "on the label text";
    }

    // A linear shape too: its line, its solid head and its label
    ShapeStyle ast = style();
    ast.endHead = ArrowHead::Triangle;
    ast.opacity = 0.0;
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 100}, {400, 100}}, Color(0x000000U), ast);
    arrow->setLabel(label("Label", 20));
    ASSERT_NE(arrow->getLabel(), nullptr);
    const auto words = arrow->getLabel()->getBoundingBox();
    for (const auto purpose: {HitPurpose::Pick, HitPurpose::Activate}) {
        EXPECT_EQ(hitTest(*arrow, 50, 100, 1.0, purpose).kind, HitKind::None) << "on the line";
        EXPECT_EQ(hitTest(*arrow, 398, 100, 1.0, purpose).kind, HitKind::None) << "on the head";
        EXPECT_EQ(hitTest(*arrow, words.x + 1, words.y + words.height / 2, 1.0, purpose).kind, HitKind::None)
                << "on the label text";
    }
}

TEST(ShapeHitTest, BindBorderBandAndOpaqueInteriorOcclusion) {
    // Large container rectangle: 200 x 120 centered at (200, 200) -> x in [100, 300], y in [140, 260]
    ShapeStyle hollowStyle = style(0.0);
    auto hollowBox = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 120, 0}, Color(0x000000U), hollowStyle);
    // Deep interior does NOT bind and does NOT occlude
    const Hit hollowCenter = hitTest(*hollowBox, 200, 200, 1.0, HitPurpose::Bind);
    EXPECT_EQ(hollowCenter.kind, HitKind::None);
    EXPECT_FALSE(hollowCenter.occludes);
    // Border band (within BIND_SNAP_PX pt of edge) DOES bind
    const Hit hollowBorder = hitTest(*hollowBox, 105, 200, 1.0, HitPurpose::Bind);
    EXPECT_EQ(hollowBorder.kind, HitKind::Outline);
    EXPECT_FALSE(hollowBorder.occludes);
    // Outside within snap distance DOES bind
    const Hit hollowOutside =
            hitTest(*hollowBox, 100 - xoj::interaction::BIND_SNAP_PX + 2.0, 200, 1.0, HitPurpose::Bind);
    EXPECT_EQ(hollowOutside.kind, HitKind::Outline);
    // Strictly at snap distance does NOT bind
    EXPECT_EQ(hitTest(*hollowBox, 100 - xoj::interaction::BIND_SNAP_PX, 200, 1.0, HitPurpose::Bind).kind,
              HitKind::None);

    // Opaque container interior does NOT bind itself, but DOES occlude shapes behind it
    ShapeStyle opaqueStyle = style(0.0);
    opaqueStyle.fill = Color(0xffffffffU);
    opaqueStyle.opacity = 1.0;
    auto opaqueBox = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 120, 0}, Color(0x000000U), opaqueStyle);
    const Hit opaqueCenter = hitTest(*opaqueBox, 200, 200, 1.0, HitPurpose::Bind);
    EXPECT_EQ(opaqueCenter.kind, HitKind::None);
    EXPECT_TRUE(opaqueCenter.occludes);
    // Border band of opaque box binds
    const Hit opaqueBorder = hitTest(*opaqueBox, 105, 200, 1.0, HitPurpose::Bind);
    EXPECT_EQ(opaqueBorder.kind, HitKind::Outline);
    EXPECT_TRUE(opaqueBorder.occludes);

    // Translucent fill does NOT occlude
    opaqueStyle.fill = Color(0x80ffffffU);
    auto transBox = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 120, 0}, Color(0x000000U), opaqueStyle);
    EXPECT_FALSE(hitTest(*transBox, 200, 200, 1.0, HitPurpose::Bind).occludes);

    // Tiny node (half-size <= BIND_SNAP_PX): binds everywhere inside
    auto tiny = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 16, 16, 0}, Color(0x000000U), hollowStyle);
    EXPECT_EQ(hitTest(*tiny, 200, 200, 1.0, HitPurpose::Bind).kind, HitKind::Outline);
}
