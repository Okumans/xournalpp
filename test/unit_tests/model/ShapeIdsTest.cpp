#include <memory>   // for unique_ptr
#include <utility>  // for move
#include <vector>   // for vector

#include <gtest/gtest.h>

#include "model/Element.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/Shape.h"
#include "model/ShapeIds.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Color.h"

namespace {
std::unique_ptr<Shape> box() {
    return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 40, 0}, Color(0xff0000U), ShapeStyle{});
}

std::unique_ptr<Shape> arrow(ShapeId start, ShapeId end) {
    auto a = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {50, 50}}, Color(0x000000U), ShapeStyle{});
    a->setBinding(ShapeEnd::Start, {start});
    a->setBinding(ShapeEnd::End, {end});
    return a;
}
}  // namespace

TEST(ShapeIds, RemapKeepsInternalBindings) {
    auto a = box();
    auto b = box();
    auto arr = arrow(a->getId(), b->getId());
    const ShapeId oldA = a->getId(), oldB = b->getId(), oldArrow = arr->getId();
    Stroke stroke;
    std::vector<Element*> batch{arr.get(), a.get(), &stroke, b.get()};
    xoj::shape::remapIds(batch);

    EXPECT_NE(a->getId(), oldA);
    EXPECT_NE(b->getId(), oldB);
    EXPECT_NE(arr->getId(), oldArrow);
    EXPECT_NE(a->getId(), b->getId());
    // The arrow is bound to the new ids, whatever the order of the batch
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, a->getId());
    EXPECT_EQ(arr->getBinding(ShapeEnd::End).target, b->getId());
}

TEST(ShapeIds, RemapDropsExternal) {
    auto outside = box();
    auto inside = box();
    auto arr = arrow(outside->getId(), inside->getId());
    std::vector<Element*> only{arr.get()};
    xoj::shape::remapIds(only);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(arr->getBinding(ShapeEnd::End).target, 0U);

    // One target inside the batch, one outside
    auto arr2 = arrow(outside->getId(), inside->getId());
    std::vector<Element*> partial{arr2.get(), inside.get()};
    xoj::shape::remapIds(partial);
    EXPECT_EQ(arr2->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(arr2->getBinding(ShapeEnd::End).target, inside->getId());
}

TEST(ShapeIds, RemapDropsBindingsToShapesThatAreNotClosed) {
    auto other = arrow(0, 0);
    auto arr = arrow(other->getId(), 0);
    std::vector<Element*> batch{arr.get(), other.get()};
    xoj::shape::remapIds(batch);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, 0U);
}

TEST(ShapeIds, RemapOfTwoCopiesIsIndependent) {
    // Two pastes of the same clipboard: each pair is bound to itself only
    auto make = [](ShapeId targetId) {
        auto t = box();
        t->setId(targetId);
        auto a = arrow(targetId, 0);
        return std::pair{std::move(t), std::move(a)};
    };
    auto [t1, a1] = make(0x77);
    auto [t2, a2] = make(0x77);
    std::vector<Element*> first{t1.get(), a1.get()}, second{t2.get(), a2.get()};
    xoj::shape::remapIds(first);
    xoj::shape::remapIds(second);
    EXPECT_NE(t1->getId(), t2->getId());
    EXPECT_EQ(a1->getBinding(ShapeEnd::Start).target, t1->getId());
    EXPECT_EQ(a2->getBinding(ShapeEnd::Start).target, t2->getId());
}

TEST(ShapeIds, RemapDoesNotBindUnboundEndsToUnassignedClosedShape) {
    auto unassigned = box();
    unassigned->setId(0);
    auto arr = arrow(0, 0);
    std::vector<Element*> batch{unassigned.get(), arr.get()};
    xoj::shape::remapIds(batch);
    EXPECT_NE(unassigned->getId(), 0U);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(arr->getBinding(ShapeEnd::End).target, 0U);
}

TEST(ShapeIds, RemapKeepsThreePointSelfBinding) {
    auto target = box();
    auto loop = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {100, 150}, {20, 20}}, Color(0x000000U), ShapeStyle{});
    loop->setBinding(ShapeEnd::Start, {target->getId()});
    loop->setBinding(ShapeEnd::End, {target->getId()});
    const ShapeId oldTarget = target->getId();
    std::vector<Element*> batch{target.get(), loop.get()};
    xoj::shape::remapIds(batch);

    EXPECT_NE(target->getId(), oldTarget);
    EXPECT_EQ(loop->getBinding(ShapeEnd::Start).target, target->getId());
    EXPECT_EQ(loop->getBinding(ShapeEnd::End).target, target->getId());
}

TEST(ShapeIds, RemapIncludesStandaloneText) {
    auto t = std::make_unique<Text>();
    t->setText("Hello");
    auto b = box();
    auto arr = arrow(t->getId(), b->getId());
    const ShapeId oldTextId = t->getId();
    const ShapeId oldBoxId = b->getId();
    std::vector<Element*> batch{arr.get(), t.get(), b.get()};
    xoj::shape::remapIds(batch);

    EXPECT_NE(t->getId(), 0U);
    EXPECT_NE(t->getId(), oldTextId);
    EXPECT_NE(b->getId(), oldBoxId);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, t->getId());
    EXPECT_EQ(arr->getBinding(ShapeEnd::End).target, b->getId());

    // Text outside the batch drops the binding
    auto arrExternal = arrow(t->getId(), b->getId());
    std::vector<Element*> partial{arrExternal.get(), b.get()};
    xoj::shape::remapIds(partial);
    EXPECT_EQ(arrExternal->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(arrExternal->getBinding(ShapeEnd::End).target, b->getId());
}

TEST(ShapeIds, RemapIncludesTexImageAndImageAndIgnoresLink) {
    auto tex = std::make_unique<TexImage>();
    auto img = std::make_unique<Image>();
    auto link = std::make_unique<Link>();
    const ShapeId oldTexId = tex->getId();
    const ShapeId oldImgId = img->getId();
    const ShapeId oldLinkId = link->getId();
    ASSERT_NE(oldTexId, 0U);
    ASSERT_NE(oldImgId, 0U);
    EXPECT_EQ(link->getBindingId(), 0U);

    auto arr = arrow(oldTexId, oldImgId);
    auto arrToLink = arrow(oldLinkId, 0);
    std::vector<Element*> batch{arr.get(), tex.get(), img.get(), link.get(), arrToLink.get()};
    xoj::shape::remapIds(batch);

    EXPECT_NE(tex->getId(), oldTexId);
    EXPECT_NE(img->getId(), oldImgId);
    EXPECT_EQ(link->getId(), oldLinkId);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, tex->getId());
    EXPECT_EQ(arr->getBinding(ShapeEnd::End).target, img->getId());
    EXPECT_EQ(arrToLink->getBinding(ShapeEnd::Start).target, 0U);
}

TEST(ShapeIds, RemapKeepsTheAnchors) {
    auto target = box();
    auto arr = arrow(target->getId(), 0);
    arr->setBinding(ShapeEnd::Start, {target->getId(), xoj::util::Point<double>{0.25, 0.75}});
    std::vector<Element*> batch{arr.get(), target.get()};
    xoj::shape::remapIds(batch);

    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).target, target->getId());
    ASSERT_TRUE(arr->getBinding(ShapeEnd::Start).anchor.has_value());
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).anchor->x, 0.25);
    EXPECT_EQ(arr->getBinding(ShapeEnd::Start).anchor->y, 0.75);
}
