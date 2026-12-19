/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Per-element select-tool behaviour: registry dispatch and the default hit rule
 *
 * @license GNU GPLv2 or later
 */

#include <memory>    // for unique_ptr, make_unique
#include <typeinfo>  // for typeid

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
    EXPECT_EQ(typeid(interactionFor(*arrow)), typeid(LinearShapeInteraction));
    EXPECT_NE(&interactionFor(*rect), &interactionFor(*arrow));

    // One shared instance per implementation: lookups are stable.
    auto rect2 = Shape::makeClosed(ShapeKind::Ellipse, {{0, 0}, 10, 10, 0}, Color(0x000000U), ShapeStyle{});
    EXPECT_EQ(&interactionFor(*rect), &interactionFor(*rect2));
}

TEST(ElementInteraction, DefaultHitMatchesOldRule) {
    auto stroke = horizontalStroke();
    const HitContext ctx{1.0, TOOL_SMART_SELECT};
    const auto& in = interactionFor(*stroke);

    EXPECT_DOUBLE_EQ(DEFAULT_HIT_RADIUS, 0.5);

    Hit on = in.hitTest(*stroke, 50, 10, ctx);
    EXPECT_EQ(on.kind, HitKind::Outline);
    EXPECT_DOUBLE_EQ(on.distance, 0.0);

    Hit near = in.hitTest(*stroke, 50, 10.9, ctx);
    EXPECT_EQ(near.kind, HitKind::Outline);
    EXPECT_NEAR(near.distance, 0.4, 1e-9);

    EXPECT_EQ(in.hitTest(*stroke, 50, 11.1, ctx).kind, HitKind::None);
    EXPECT_EQ(in.hitTest(*stroke, 50, 11.0, ctx).kind, HitKind::None);  // strict, as before
    EXPECT_EQ(in.hitTest(*stroke, 300, 10, ctx).kind, HitKind::None);

    // The default rule does not depend on the zoom.
    EXPECT_EQ(in.hitTest(*stroke, 50, 10.9, HitContext{4.0, TOOL_SELECT_OBJECT}).kind, HitKind::Outline);
    EXPECT_EQ(in.hitTest(*stroke, 50, 11.1, HitContext{4.0, TOOL_SELECT_OBJECT}).kind, HitKind::None);
}
