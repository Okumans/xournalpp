/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Per-element select-tool behaviour: registry dispatch and the default hit rule
 *
 * @license GNU GPLv2 or later
 */

#include <cstddef>   // for size_t
#include <memory>    // for unique_ptr, make_unique
#include <typeinfo>  // for typeid
#include <vector>    // for vector

#include <gtest/gtest.h>

#include "control/ToolEnums.h"
#include "control/interaction/ElementInteraction.h"
#include "control/interaction/ImageInteraction.h"
#include "control/interaction/LinkInteraction.h"
#include "control/interaction/ShapeInteraction.h"
#include "control/interaction/StrokeInteraction.h"
#include "control/interaction/TexImageInteraction.h"
#include "control/interaction/TextInteraction.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Color.h"

using namespace xoj::interaction;

namespace {
std::unique_ptr<Stroke> horizontalStroke() {
    auto s = std::make_unique<Stroke>();
    s->setWidth(1.0);  // edge at y = 10.5: distances below are measured from there
    s->addPoint(Point(10, 10));
    s->addPoint(Point(110, 10));
    return s;
}

/// An L with a 1 pt stroke. The bounding box covers a whole square, so a point beside the long edge passes the rough
/// intersectsArea() check and only the `d < r` comparison decides.
std::unique_ptr<Stroke> lShapedStroke() {
    auto s = std::make_unique<Stroke>();
    s->setWidth(1.0);
    s->addPoint(Point(10, 10));
    s->addPoint(Point(110, 10));
    s->addPoint(Point(110, 110));
    return s;
}
}  // namespace

TEST(ElementInteraction, RegistryDispatch) {
    auto stroke = horizontalStroke();
    Text text;
    TexImage tex;
    Link link;
    Image image;
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 40, 20, 0}, Color(0x000000U), ShapeStyle{});
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {100, 0}}, Color(0x000000U), ShapeStyle{});

    EXPECT_EQ(typeid(interactionFor(*stroke)), typeid(StrokeInteraction));
    EXPECT_EQ(typeid(interactionFor(text)), typeid(TextInteraction));
    EXPECT_EQ(typeid(interactionFor(tex)), typeid(TexImageInteraction));
    EXPECT_EQ(typeid(interactionFor(link)), typeid(LinkInteraction));
    EXPECT_EQ(typeid(interactionFor(image)), typeid(ImageInteraction));
    EXPECT_EQ(typeid(interactionFor(*rect)), typeid(ClosedShapeInteraction));
    EXPECT_EQ(typeid(interactionFor(*arrow)), typeid(ArrowInteraction));
    EXPECT_NE(&interactionFor(*rect), &interactionFor(*arrow));

    // One shared instance per implementation: lookups are stable.
    auto rect2 = Shape::makeClosed(ShapeKind::Ellipse, {{0, 0}, 10, 10, 0}, Color(0x000000U), ShapeStyle{});
    EXPECT_EQ(&interactionFor(*rect), &interactionFor(*rect2));
}

TEST(ElementInteraction, DefaultHitMatchesOldRule) {
    auto stroke = horizontalStroke();
    const HitContext ctx{1.0, TOOL_SMART_SELECT};
    const auto& in = interactionFor(*stroke);

    EXPECT_DOUBLE_EQ(CLASSIC_PICK_RADIUS, 0.5);
    EXPECT_DOUBLE_EQ(CLASSIC_ACTIVATE_RADIUS, 5.0);

    Hit on = in.hitTest(*stroke, 50, 10, ctx);
    EXPECT_EQ(on.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(on.distance, 0.0);

    Hit near = in.hitTest(*stroke, 50, 10.9, ctx);
    EXPECT_EQ(near.kind, HitKind::Outline);
    EXPECT_NEAR(near.distance, 0.4, 1e-9);

    EXPECT_EQ(in.hitTest(*stroke, 50, 11.1, ctx).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*stroke, 50, 11.0, ctx).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*stroke, 300, 10, ctx).kind, HitKind::None);

    // The default rule does not depend on the zoom.
    EXPECT_EQ(in.hitTest(*stroke, 50, 10.9, HitContext{4.0, TOOL_SELECT_OBJECT}).kind, HitKind::Outline);
    EXPECT_EQ(in.hitTest(*stroke, 50, 11.1, HitContext{4.0, TOOL_SELECT_OBJECT}).kind, HitKind::None);
}

TEST(ElementInteraction, DefaultHitBoundaryIsStrict) {
    // Inside the bounding box, exactly CLASSIC_PICK_RADIUS (0.5) from the stroke's edge at y = 10.5: not a hit.
    auto stroke = lShapedStroke();
    const HitContext ctx{1.0, TOOL_SMART_SELECT};
    const auto& in = interactionFor(*stroke);

    EXPECT_TRUE(stroke->intersectsArea(60 - 0.5, 11.0 - 0.5, 1.0, 1.0));  // the rough check does not reject it
    EXPECT_DOUBLE_EQ(stroke->distanceTo(60, 11.0), CLASSIC_PICK_RADIUS);
    EXPECT_EQ(in.hitTest(*stroke, 60, 11.0, ctx).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*stroke, 60, 10.99, ctx).kind, HitKind::Outline);
}

TEST(ElementInteraction, ClassicRuleHasAWiderRadiusForActivate) {
    // A double-click on a selected element is more generous than a click
    auto stroke = horizontalStroke();
    const auto& in = interactionFor(*stroke);
    const HitContext pick{1.0, TOOL_SMART_SELECT, HitPurpose::Pick};
    const HitContext activate{1.0, TOOL_SMART_SELECT, HitPurpose::Activate};
    EXPECT_EQ(in.hitTest(*stroke, 50, 14, pick).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*stroke, 50, 14, activate).kind, HitKind::Outline);
    EXPECT_EQ(in.hitTest(*stroke, 50, 16, activate).kind, HitKind::None);  // 5.5 from the edge
}

TEST(ElementInteraction, ShapesUseScreenToleranceForBothPurposes) {
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 100, 60, 0}, Color(0x000000U), ShapeStyle{});
    const auto& in = interactionFor(*rect);
    const double top = 100 - 30 - rect->getStyle().width / 2.0;  // outer edge of the top side
    for (auto purpose: {HitPurpose::Pick, HitPurpose::Activate}) {
        const HitContext ctx{1.0, TOOL_SMART_SELECT, purpose};
        // 5 px above the edge at zoom 1 is a hit, with the classic radius it would not be
        EXPECT_EQ(in.hitTest(*rect, 100, top - 5, ctx).kind, HitKind::Outline);
        EXPECT_EQ(in.hitTest(*rect, 100, top - 8, ctx).kind, HitKind::None);
    }
}

TEST(ElementInteraction, HollowInsideIsInteriorOnlyForActivate) {
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 100, 60, 0}, Color(0x000000U), ShapeStyle{});
    const auto& in = interactionFor(*rect);
    EXPECT_EQ(in.hitTest(*rect, 100, 100, HitContext{1.0, TOOL_SMART_SELECT, HitPurpose::Pick}).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*rect, 100, 100, HitContext{1.0, TOOL_SMART_SELECT, HitPurpose::Activate}).kind,
              HitKind::Interior);
}

TEST(ElementInteraction, KindTable) {
    // Every ShapeKind has an entry, and the closed kinds share one implementation
    for (std::size_t k = 0; k < SHAPE_KIND_COUNT; ++k) {
        EXPECT_NO_FATAL_FAILURE(interactionFor(static_cast<ShapeKind>(k)));
    }
    const ElementInteraction& closed = interactionFor(ShapeKind::Rectangle);
    EXPECT_EQ(typeid(closed), typeid(ClosedShapeInteraction));
    EXPECT_EQ(&interactionFor(ShapeKind::Diamond), &closed);
    EXPECT_EQ(&interactionFor(ShapeKind::Ellipse), &closed);

    // Line and arrow: two implementations of their own, sharing the linear base
    const ElementInteraction& line = interactionFor(ShapeKind::Line);
    const ElementInteraction& arrow = interactionFor(ShapeKind::Arrow);
    EXPECT_EQ(typeid(line), typeid(LineInteraction));
    EXPECT_EQ(typeid(arrow), typeid(ArrowInteraction));
    EXPECT_NE(&line, &arrow);
    EXPECT_NE(&line, &closed);
    EXPECT_NE(&arrow, &closed);
    EXPECT_NE(dynamic_cast<const LinearShapeInteraction*>(&line), nullptr);
    EXPECT_NE(dynamic_cast<const LinearShapeInteraction*>(&arrow), nullptr);

    // A shape element resolves through the table by its kind
    auto line1 = Shape::makeLinear(ShapeKind::Line, {{0, 0}, {100, 0}}, Color(0x000000U), ShapeStyle{});
    auto diamond = Shape::makeClosed(ShapeKind::Diamond, {{50, 50}, 40, 20, 0}, Color(0x000000U), ShapeStyle{});
    EXPECT_EQ(&interactionFor(*line1), &line);
    EXPECT_EQ(&interactionFor(*diamond), &closed);
}

TEST(ElementInteraction, DefaultLookIsFrame) {
    auto stroke = horizontalStroke();
    Text text;
    TexImage tex;
    Link link;
    Image image;
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{50, 50}, 40, 20, 0}, Color(0x000000U), ShapeStyle{});
    auto line = Shape::makeLinear(ShapeKind::Line, {{0, 0}, {100, 0}}, Color(0x000000U), ShapeStyle{});
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {100, 0}}, Color(0x000000U), ShapeStyle{});

    const std::vector<const Element*> all{stroke.get(), &text,      &tex,       &link,
                                          &image,       rect.get(), line.get(), arrow.get()};
    for (const Element* e: all) {
        const ElementInteraction& i = interactionFor(*e);
        EXPECT_EQ(i.selectionLook(*e), SelectionLook::Frame) << typeid(i).name();
        EXPECT_TRUE(i.handles(*e).empty()) << typeid(i).name();
    }
}
