/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * The one pick rule of the select tools: xoj::interaction::pickAt
 *
 * @license GNU GPLv2 or later
 */

#include <memory>  // for unique_ptr, make_unique
#include <vector>  // for vector

#include <gtest/gtest.h>

#include "control/ToolEnums.h"
#include "control/interaction/ElementInteraction.h"
#include "control/interaction/PickAt.h"
#include "model/Element.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"

using namespace xoj::interaction;

namespace {
/// A horizontal 1 pt stroke along y from x = 10 to x = 110: its edges are at y +- 0.5
std::unique_ptr<Stroke> strokeAt(double y) {
    auto s = std::make_unique<Stroke>();
    s->setWidth(1.0);
    s->addPoint(Point(10, y));
    s->addPoint(Point(110, y));
    return s;
}

/// A rectangle centred on (60, 50), 100 x 60
std::unique_ptr<Shape> rectangle(std::optional<Color> fill = std::nullopt) {
    ShapeStyle style;
    style.fill = fill;
    return Shape::makeClosed(ShapeKind::Rectangle, {{60, 50}, 100, 60, 0}, Color(0xff000000U), style);
}

PickLayer layerOf(std::vector<const Element*> backToFront, Layer::Index id = 0) {
    return PickLayer{std::move(backToFront), id};
}

const HitContext PICK{1.0, TOOL_SMART_SELECT, HitPurpose::Pick};
const HitContext ACTIVATE{1.0, TOOL_SMART_SELECT, HitPurpose::Activate};
}  // namespace

TEST(PickAt, NothingUnderThePress) {
    auto s = strokeAt(10);
    const std::vector<PickLayer> layers{layerOf({s.get()})};
    EXPECT_FALSE(pickAt(layers, 50, 30, PICK));
    EXPECT_FALSE(pickAt({}, 50, 30, PICK));
}

TEST(PickAt, NearestOutlineWins) {
    // The front stroke is 0.3 away, the one behind it 0.2: the nearer one wins although it is behind
    auto back = strokeAt(10.0);
    auto front = strokeAt(11.5);
    const std::vector<PickLayer> layers{layerOf({back.get(), front.get()})};
    const auto picked = pickAt(layers, 50, 10.7, PICK);
    ASSERT_TRUE(picked);
    EXPECT_EQ(picked.element, back.get());
    EXPECT_EQ(picked.index, 0U);
    EXPECT_NEAR(picked.hit.distance, 0.2, 1e-9);
}

TEST(PickAt, ExactHitInFrontWinsATie) {
    auto back = strokeAt(10);
    auto front = strokeAt(10);
    const std::vector<PickLayer> layers{layerOf({back.get(), front.get()})};
    const auto picked = pickAt(layers, 50, 10, PICK);
    ASSERT_TRUE(picked);
    EXPECT_EQ(picked.element, front.get());
    EXPECT_EQ(picked.index, 1U);
    EXPECT_DOUBLE_EQ(picked.hit.distance, 0.0);
}

TEST(PickAt, OpaqueFillHidesWhatLiesBehind) {
    // A stroke exactly under the press, behind an opaque rectangle: the rectangle wins although its fill-only hit
    // ranks below the stroke's exact hit
    auto stroke = strokeAt(50);
    auto filled = rectangle(Color(0xff00ff00U));
    const std::vector<PickLayer> layers{layerOf({stroke.get(), filled.get()})};
    EXPECT_EQ(pickAt(layers, 60, 50, PICK).element, filled.get());

    // A translucent fill does not hide it
    auto translucent = rectangle(Color(0x8000ff00U));
    const std::vector<PickLayer> seeThrough{layerOf({stroke.get(), translucent.get()})};
    EXPECT_EQ(pickAt(seeThrough, 60, 50, PICK).element, stroke.get());

    // An opaque fill on a layer above ends the search too
    const std::vector<PickLayer> twoLayers{layerOf({filled.get()}, 2), layerOf({stroke.get()}, 1)};
    EXPECT_EQ(pickAt(twoLayers, 60, 50, PICK).element, filled.get());
}

TEST(PickAt, TopLayerFirst) {
    // The lower layer has an exact hit, the top layer a near one: the top layer wins
    auto low = strokeAt(10);
    auto top = strokeAt(10.8);
    const std::vector<PickLayer> layers{layerOf({top.get()}, 2), layerOf({low.get()}, 1)};
    const auto picked = pickAt(layers, 50, 10, PICK);
    ASSERT_TRUE(picked);
    EXPECT_EQ(picked.element, top.get());
    EXPECT_EQ(picked.layer, 0U);

    // Nothing on the top layer: the search goes on below
    const auto below = pickAt(layers, 50, 9.6, PICK);
    ASSERT_TRUE(below);
    EXPECT_EQ(below.element, low.get());
    EXPECT_EQ(below.layer, 1U);
}

TEST(PickAt, InteriorOnlyOnRequestAndAfterOutlines) {
    auto hollow = rectangle();
    const std::vector<PickLayer> layers{layerOf({hollow.get()})};
    EXPECT_FALSE(pickAt(layers, 60, 50, PICK)) << "a click on the empty inside picks nothing";
    EXPECT_FALSE(pickAt(layers, 60, 50, ACTIVATE)) << "Interior is a fallback the caller asks for";
    const auto inside = pickAt(layers, 60, 50, PICK, {.interior = true});
    ASSERT_TRUE(inside);
    EXPECT_EQ(inside.element, hollow.get());
    EXPECT_EQ(inside.hit.kind, HitKind::Interior);

    // An Outline hit on a lower layer beats the inside of a hollow shape above it
    auto stroke = strokeAt(50);
    const std::vector<PickLayer> twoLayers{layerOf({hollow.get()}, 2), layerOf({stroke.get()}, 1)};
    EXPECT_EQ(pickAt(twoLayers, 60, 50, PICK, {.interior = true}).element, stroke.get());
}

TEST(PickAt, TheContextSetsTheRadius) {
    // An already selected element is picked more generously (CLASSIC_ACTIVATE_RADIUS) than by a click
    auto s = strokeAt(10);
    const std::vector<PickLayer> layers{layerOf({s.get()})};
    EXPECT_FALSE(pickAt(layers, 50, 13, PICK));
    EXPECT_EQ(pickAt(layers, 50, 13, ACTIVATE).element, s.get());
}

TEST(PickAt, TextBoxOnTopOfAShapeWins) {
    auto hollow = rectangle();
    auto text = std::make_unique<Text>();
    text->setText("On top");
    text->setFont(XojFont("Sans", 14));
    text->move(40, 40);
    const std::vector<PickLayer> layers{layerOf({hollow.get(), text.get()})};
    const auto picked = pickAt(layers, 45, 45, PICK, {.interior = true});
    EXPECT_EQ(picked.element, text.get());
}

TEST(PickAt, PickLayersSearchesVisibleLayersTopmostFirst) {
    XojPage page(500, 500);  // layer 1
    page.addLayer(xoj::test::writeTo(page), new Layer());
    page.addLayer(xoj::test::writeTo(page), new Layer());
    page.setSelectedLayerId(xoj::test::writeTo(page), 2);
    page.getLayers()[0]->addElement(xoj::test::writeTo(*page.getLayers()[0]), strokeAt(10));
    page.getLayers()[1]->addElement(xoj::test::writeTo(*page.getLayers()[1]), strokeAt(20));
    page.getLayers()[2]->addElement(xoj::test::writeTo(*page.getLayers()[2]), strokeAt(30));
    page.getLayers()[1]->setVisible(xoj::test::writeTo(*page.getLayers()[1]), false);

    // A hidden selected layer shows nothing to click on
    EXPECT_TRUE(pickLayers(page, false).empty());
    page.setSelectedLayerId(xoj::test::writeTo(page), 3);
    const auto single = pickLayers(page, false);
    ASSERT_EQ(single.size(), 1U);
    EXPECT_EQ(single[0].layerId, 3U);
    ASSERT_EQ(single[0].elements.size(), 1U);

    const auto multi = pickLayers(page, true);
    ASSERT_EQ(multi.size(), 2U) << "the hidden layer is skipped";
    EXPECT_EQ(multi[0].layerId, 3U);
    EXPECT_EQ(multi[1].layerId, 1U);
    EXPECT_EQ(multi[0].elements.front(), page.getLayers()[2]->getElementsView()[0]);
}

TEST(PickAt, HandleBeatsOutline) {
    // A stroke exactly under the press (0 pt) and an endpoint handle of another element 3 px away: the handle wins
    auto stroke = strokeAt(10);
    auto line = Shape::makeLinear(ShapeKind::Line, {{53, 10}, {53, 200}}, Color(0xff000000U), ShapeStyle{});
    const std::vector<ElementHandle> dots{{HandleRole::Endpoint, 0, {53, 10}}, {HandleRole::Endpoint, 1, {53, 200}}};
    const std::vector<HandleSet> sets{{line.get(), dots}};
    const std::vector<PickLayer> layers{layerOf({stroke.get()})};

    const auto picked = pickAt(layers, 50, 10, PICK, {.handles = sets});
    ASSERT_TRUE(picked);
    EXPECT_EQ(picked.element, line.get());
    EXPECT_EQ(picked.hit.kind, HitKind::Handle);
    EXPECT_EQ(picked.hit.handle, 0U);
    EXPECT_EQ(picked.index, 0U) << "the index of the handle set";
    EXPECT_NEAR(picked.hit.distance, 3.0, 1e-9);

    // No handle in range: the layers are searched as before
    const auto below = pickAt(layers, 30, 10, PICK, {.handles = sets});
    EXPECT_EQ(below.element, stroke.get());
    EXPECT_EQ(below.hit.kind, HitKind::Outline);
}

TEST(PickAt, EndpointOutranksMidpoint) {
    // A midpoint 2 px away and an endpoint 8 px away: the endpoint wins (a future midpoint never steals an end)
    auto line = Shape::makeLinear(ShapeKind::Line, {{58, 30}, {158, 30}}, Color(0xff000000U), ShapeStyle{});
    const std::vector<ElementHandle> handles{{HandleRole::Midpoint, 0, {52, 30}}, {HandleRole::Endpoint, 0, {58, 30}}};
    const std::vector<HandleSet> sets{{line.get(), handles}};

    const auto picked = pickAt({}, 50, 30, PICK, {.handles = sets});
    ASSERT_TRUE(picked);
    EXPECT_EQ(picked.hit.kind, HitKind::Handle);
    EXPECT_EQ(picked.hit.handle, 1U);

    // Within one rank the nearest wins
    const std::vector<ElementHandle> ends{{HandleRole::Endpoint, 0, {58, 30}}, {HandleRole::Endpoint, 1, {53, 30}}};
    const std::vector<HandleSet> endSets{{line.get(), ends}};
    EXPECT_EQ(pickAt({}, 50, 30, PICK, {.handles = endSets}).hit.handle, 1U);

    // A midpoint alone in range is still a hit
    const std::vector<ElementHandle> mid{{HandleRole::Midpoint, 3, {52, 30}}, {HandleRole::Endpoint, 0, {80, 30}}};
    const std::vector<HandleSet> midSets{{line.get(), mid}};
    EXPECT_EQ(pickAt({}, 50, 30, PICK, {.handles = midSets}).hit.handle, 0U);
}

TEST(PickAt, HandleRadiusIsScreenPixels) {
    // At zoom 2, 11 screen px = 5.5 pt hits and 13 screen px = 6.5 pt misses (the radius is 12 screen px)
    auto line = Shape::makeLinear(ShapeKind::Line, {{0, 0}, {100, 0}}, Color(0xff000000U), ShapeStyle{});
    const HitContext zoom2{2.0, TOOL_SMART_SELECT, HitPurpose::Pick};
    const std::vector<ElementHandle> near{{HandleRole::Endpoint, 0, {55.5, 300}}};
    const std::vector<ElementHandle> far{{HandleRole::Endpoint, 0, {56.5, 300}}};
    const std::vector<HandleSet> nearSet{{line.get(), near}};
    const std::vector<HandleSet> farSet{{line.get(), far}};
    EXPECT_EQ(pickAt({}, 50, 300, zoom2, {.handles = nearSet}).hit.kind, HitKind::Handle);
    EXPECT_FALSE(pickAt({}, 50, 300, zoom2, {.handles = farSet}));
}

TEST(PickAt, BindNearestOutlineNestedShapes) {
    // Big hollow box centred at (100, 100), 120 x 100 (x in [40, 160], y in [50, 150])
    // Small hollow box inside it, centred at (100, 100), 40 x 40 (x in [80, 120], y in [80, 120])
    ShapeStyle style;
    style.width = 0.0;
    auto big = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 120, 100, 0}, Color(0xff000000U), style);
    auto small = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 40, 40, 0}, Color(0xff000000U), style);
    auto line = Shape::makeLinear(ShapeKind::Line, {{20, 100}, {180, 100}}, Color(0xff000000U), style);
    auto stroke = strokeAt(100);
    auto text = std::make_unique<Text>();
    text->setText("Label");
    text->setFont(XojFont("Sans", 14));
    text->move(90, 90);

    // Press in small box's border band (x = 115, outline at x = 120): small box wins even when behind big box
    const HitContext bindZoom1{1.0, TOOL_NONE, HitPurpose::Bind};
    const std::vector<PickLayer> nested{layerOf({small.get(), big.get()})};
    const auto pickedNested = pickAt(nested, 115, 100, bindZoom1);
    ASSERT_TRUE(pickedNested);
    EXPECT_EQ(pickedNested.element, small.get());
    // Dead centre (100, 100) is > 10 px from both outlines: neither binds (free interior)
    EXPECT_FALSE(pickAt(nested, 100, 100, bindZoom1));

    // Within BIND_SNAP_PX outside big box (x = 160 + BIND_SNAP_PX - 2) hits; beyond misses
    const std::vector<PickLayer> justBig{layerOf({big.get()})};
    EXPECT_EQ(pickAt(justBig, 160 + xoj::interaction::BIND_SNAP_PX - 2.0, 100, bindZoom1).element, big.get());
    EXPECT_FALSE(pickAt(justBig, 160 + xoj::interaction::BIND_SNAP_PX + 2.0, 100, bindZoom1));

    // At zoom 2, BIND_SNAP_PX - 2 screen px hits, BIND_SNAP_PX + 2 screen px misses
    const HitContext bindZoom2{2.0, TOOL_NONE, HitPurpose::Bind};
    EXPECT_EQ(pickAt(justBig, 160 + (xoj::interaction::BIND_SNAP_PX - 2.0) / 2.0, 100, bindZoom2).element, big.get());
    EXPECT_FALSE(pickAt(justBig, 160 + (xoj::interaction::BIND_SNAP_PX + 2.0) / 2.0, 100, bindZoom2));

    // Opacity-0 closed shape never binds
    ShapeStyle hiddenStyle;
    hiddenStyle.opacity = 0;
    auto hidden = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 80, 0}, Color(0xff000000U), hiddenStyle);
    const std::vector<PickLayer> onlyHidden{layerOf({hidden.get()})};
    EXPECT_FALSE(pickAt(onlyHidden, 100, 100, bindZoom1));
    EXPECT_FALSE(pickAt(onlyHidden, 138, 100, bindZoom1));

    // Linear shape and stroke never bind
    const std::vector<PickLayer> nonBindable{layerOf({line.get(), stroke.get()})};
    EXPECT_FALSE(pickAt(nonBindable, 100, 100, bindZoom1));
    EXPECT_FALSE(pickAt(nonBindable, 95, 95, bindZoom1));

    // Standalone Text IS bindable (inside its padded bounding box)
    const std::vector<PickLayer> justText{layerOf({text.get()})};
    EXPECT_EQ(pickAt(justText, 95, 95, bindZoom1).element, text.get());
}

TEST(PickAt, BindOpaqueOcclusionAndTopmostTieBreak) {
    ShapeStyle opaqueStyle;
    opaqueStyle.width = 0.0;
    opaqueStyle.fill = Color(0xff00ff00U);
    opaqueStyle.opacity = 1.0;

    ShapeStyle hollowStyle;
    hollowStyle.width = 0.0;

    // Small hollow box behind a larger opaque box: opaque front shape does not bind in its deep interior,
    // AND still occludes the box behind it
    auto smallBack = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 40, 40, 0}, Color(0xff000000U), hollowStyle);
    auto bigOpaqueFront =
            Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 120, 100, 0}, Color(0xff000000U), opaqueStyle);
    const HitContext bindZoom1{1.0, TOOL_NONE, HitPurpose::Bind};
    const std::vector<PickLayer> occluded{layerOf({smallBack.get(), bigOpaqueFront.get()})};
    EXPECT_FALSE(pickAt(occluded, 100, 100, bindZoom1));
    EXPECT_FALSE(pickAt(occluded, 115, 100, bindZoom1));
    // Border band of the opaque front shape still binds itself
    EXPECT_EQ(pickAt(occluded, 155, 100, bindZoom1).element, bigOpaqueFront.get());

    // Equal-distance tie-break in border band (x = 125, outline at x = 130): topmost box wins
    auto back = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 60, 0}, Color(0xff000000U), hollowStyle);
    auto front = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 60, 60, 0}, Color(0xff000000U), hollowStyle);
    const std::vector<PickLayer> tied{layerOf({back.get(), front.get()})};
    EXPECT_EQ(pickAt(tied, 125, 100, bindZoom1).element, front.get());

    // Strict boundary: exactly at BIND_SNAP_PX misses
    const std::vector<PickLayer> justBack{layerOf({back.get()})};
    EXPECT_FALSE(pickAt(justBack, 130 + xoj::interaction::BIND_SNAP_PX, 100, bindZoom1));
}

namespace {
std::string makePickTestPngBytes(int w, int h) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    std::string out;
    cairo_surface_write_to_png_stream(
            surface.get(),
            [](void* closure, const unsigned char* data, unsigned int length) -> cairo_status_t {
                static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &out);
    return out;
}
}  // namespace

TEST(PickAt, BindTexImageWholeInteriorAndSnapBand) {
    auto tex = std::make_unique<TexImage>();
    tex->setText("E=mc^2");
    ASSERT_TRUE(tex->loadData(makePickTestPngBytes(120, 80)));
    tex->move(100, 100);  // raw [100..220] x [100..180], padded [96..224] x [96..184]

    const HitContext bindZoom1{1.0, TOOL_NONE, HitPurpose::Bind};
    const std::vector<PickLayer> layers{layerOf({tex.get()})};
    // Deep interior binds
    EXPECT_EQ(pickAt(layers, 160, 140, bindZoom1).element, tex.get());
    // Just outside padded edge within BIND_SNAP_PX binds
    const double pad = xoj::shape::TEXT_BINDING_PAD;
    EXPECT_EQ(pickAt(layers, 220 + pad + BIND_SNAP_PX - 2.0, 140, bindZoom1).element, tex.get());
    // Beyond BIND_SNAP_PX misses
    EXPECT_FALSE(pickAt(layers, 220 + pad + BIND_SNAP_PX + 2.0, 140, bindZoom1));
}

TEST(PickAt, BindImageBorderBandsOnlyAndSmallImageAllInterior) {
    auto large = std::make_unique<Image>();
    large->setNaturalSize({120.0, 80.0});
    large->move(100, 100);  // [100..220] x [100..180]

    const HitContext bindZoom1{1.0, TOOL_NONE, HitPurpose::Bind};
    const std::vector<PickLayer> largeLayer{layerOf({large.get()})};
    // All 4 border bands within BIND_SNAP_PX bind
    EXPECT_EQ(pickAt(largeLayer, 100 + BIND_SNAP_PX - 2.0, 140, bindZoom1).element, large.get());
    EXPECT_EQ(pickAt(largeLayer, 220 - BIND_SNAP_PX + 2.0, 140, bindZoom1).element, large.get());
    EXPECT_EQ(pickAt(largeLayer, 160, 100 + BIND_SNAP_PX - 2.0, bindZoom1).element, large.get());
    EXPECT_EQ(pickAt(largeLayer, 160, 180 - BIND_SNAP_PX + 2.0, bindZoom1).element, large.get());
    // Outside within BIND_SNAP_PX binds; beyond misses
    EXPECT_EQ(pickAt(largeLayer, 220 + BIND_SNAP_PX - 2.0, 140, bindZoom1).element, large.get());
    EXPECT_FALSE(pickAt(largeLayer, 220 + BIND_SNAP_PX + 2.0, 140, bindZoom1));
    // Deep interior misses (border-band binding like closed shapes)
    EXPECT_FALSE(pickAt(largeLayer, 160, 140, bindZoom1));

    // Small image (smaller than 2 * BIND_SNAP_PX) binds everywhere inside
    auto small = std::make_unique<Image>();
    small->setNaturalSize({12.0, 12.0});
    small->move(50, 50);
    const std::vector<PickLayer> smallLayer{layerOf({small.get()})};
    EXPECT_EQ(pickAt(smallLayer, 56, 56, bindZoom1).element, small.get());
}
