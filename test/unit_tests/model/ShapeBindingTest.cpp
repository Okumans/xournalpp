#include <algorithm>  // for min, max
#include <array>      // for array
#include <cmath>      // for abs, cos, sin, sqrt
#include <memory>     // for unique_ptr
#include <utility>    // for move
#include <vector>     // for vector

#include <gtest/gtest.h>

#include "model/Image.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/ShapeGeometry.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Color.h"
#include "util/Point.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"

using namespace xoj::shape;

namespace {
constexpr double PI = 3.14159265358979323846;
constexpr double TOL = 1e-6;

ShapeStyle styleOf(double width, ShapeCorners corners = ShapeCorners::Sharp) {
    ShapeStyle s;
    s.width = width;
    s.corners = corners;
    return s;
}

std::unique_ptr<Shape> closed(ShapeKind kind, P centre, double w, double h, double angle, double width = 2.0,
                              ShapeCorners corners = ShapeCorners::Sharp) {
    return Shape::makeClosed(kind, {centre, w, h, angle}, Color(0xff0000U), styleOf(width, corners));
}

std::unique_ptr<Shape> arrowBetween(std::vector<P> pts, ShapeId start, ShapeId end) {
    auto a = Shape::makeLinear(ShapeKind::Arrow, std::move(pts), Color(0x000000U), ShapeStyle{});
    a->setBinding(ShapeEnd::Start, {start});
    a->setBinding(ShapeEnd::End, {end});
    return a;
}

double cross(P a, P b) { return a.x * b.y - a.y * b.x; }

/// Distance from p to the line through a and b
double lineDistance(P p, P a, P b) {
    const P d = b - a;
    return std::abs(cross(p - a, d)) / std::sqrt(d.x * d.x + d.y * d.y);
}

class OneTarget final: public BindingTargets {
public:
    explicit OneTarget(const Element* s): s(s) {}
    const Element* find(ShapeId id) const override {
        const auto geom = s ? bindTargetGeometry(*s) : std::nullopt;
        return geom && geom->id == id ? s : nullptr;
    }

private:
    const Element* s;
};
}  // namespace

TEST(ShapeBinding, RayHitsOutline) {
    for (const ShapeKind kind: {ShapeKind::Rectangle, ShapeKind::Diamond, ShapeKind::Ellipse}) {
        for (const ShapeCorners corners: {ShapeCorners::Sharp, ShapeCorners::Round}) {
            for (const double angle: {0.0, PI / 6}) {
                const P centre(200, 150);
                const double width = 3.0;
                auto target = closed(kind, centre, 120, 70, angle, width, corners);
                const double gap = BINDING_GAP + width / 2;
                const auto outline = *target->getOutline();
                for (const P from: {P(200, 20), P(380, 150), P(200, 330), P(30, 150), P(330, 40), P(60, 290)}) {
                    SCOPED_TRACE(::testing::Message()
                                 << "kind " << static_cast<int>(kind) << " corners " << static_cast<int>(corners)
                                 << " angle " << angle << " from " << from.x << "," << from.y);
                    const P p = boundPoint(*target, from);
                    // gap + w/2 from the outline, outside the shape
                    EXPECT_NEAR(distanceToOutline(outline, p), gap, TOL);
                    EXPECT_FALSE(containsPoint(outline[0], p));
                    // on the segment from `from` to the centre
                    EXPECT_NEAR(lineDistance(p, from, centre), 0.0, TOL);
                    EXPECT_GT((p - from).x * (centre - from).x + (p - from).y * (centre - from).y, 0.0);
                    EXPECT_LT(p.distance(from), centre.distance(from));
                }
            }
        }
    }
}

TEST(ShapeBinding, FromInsideAndAtCentre) {
    auto target = closed(ShapeKind::Rectangle, {0, 0}, 100, 60, 0, 2.0);
    const double gap = BINDING_GAP + 1.0;

    // Inside: the far side of the centre from `from`
    const P inside = boundPoint(*target, {10, 0});
    EXPECT_NEAR(inside.x, -(50 + gap), TOL);
    EXPECT_NEAR(inside.y, 0, TOL);
    const P insideBelow = boundPoint(*target, {0, -10});
    EXPECT_NEAR(insideBelow.x, 0, TOL);
    EXPECT_NEAR(insideBelow.y, 30 + gap, TOL);

    // At the centre: the fallback direction
    const P def = boundPoint(*target, {0, 0});
    EXPECT_NEAR(def.x, 50 + gap, TOL);
    EXPECT_NEAR(def.y, 0, TOL);
    const P up = boundPoint(*target, {0, 0}, {0, -1});
    EXPECT_NEAR(up.x, 0, TOL);
    EXPECT_NEAR(up.y, -(30 + gap), TOL);
}

TEST(ShapeBinding, BothEndsUseCentres) {
    auto a = closed(ShapeKind::Rectangle, {0, 0}, 80, 40, 0);
    auto b = closed(ShapeKind::Ellipse, {300, 100}, 60, 60, 0);
    Layer layer;
    auto arrow = arrowBetween({{5, 5}, {6, 6}}, a->getId(), b->getId());
    Shape* arrowPtr = arrow.get();
    Shape* aPtr = a.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(a));
    layer.addElement(xoj::test::writeTo(layer), std::move(b));
    layer.addElement(xoj::test::writeTo(layer), std::move(arrow));

    const auto onCentreSegment = [&](const Shape& s) {
        const P ca = aPtr->getFrame().centre, cb(300, 100);
        for (const P& p: s.getPoints()) {
            EXPECT_NEAR(lineDistance(p, ca, cb), 0.0, TOL);
        }
        EXPECT_LT(s.getPoints().front().distance(ca), s.getPoints().back().distance(ca));
        EXPECT_GT(s.getPoints().front().distance(cb), s.getPoints().back().distance(cb));
    };

    const Range changed = rerouteBindings(layer, LayerBindingTargets(layer));
    EXPECT_FALSE(changed.empty());
    onCentreSegment(*arrowPtr);
    // The start lies on the target's outline, offset by the gap: to the right of the rectangle, not at its centre
    EXPECT_GT(arrowPtr->getPoints().front().x, 40.0);
    EXPECT_LT(arrowPtr->getPoints().back().x, 300.0 - 30.0);

    // Rerouting again is a no-op
    const auto settled = arrowPtr->getPoints();
    EXPECT_FALSE(reroute(*arrowPtr, LayerBindingTargets(layer)));
    EXPECT_TRUE(rerouteBindings(layer, LayerBindingTargets(layer)).empty());
    EXPECT_EQ(arrowPtr->getPoints(), settled);

    // Moving the start target moves both ends along the new centre-to-centre line
    aPtr->setFrame({{0, -100}, 80, 40, 0});
    EXPECT_FALSE(rerouteBindings(layer, LayerBindingTargets(layer)).empty());
    onCentreSegment(*arrowPtr);
    const auto moved = arrowPtr->getPoints();
    EXPECT_FALSE(reroute(*arrowPtr, LayerBindingTargets(layer)));
    EXPECT_EQ(arrowPtr->getPoints(), moved);
}

TEST(ShapeBinding, OneEndBoundAimsFromTheAdjacentPoint) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0, 2.0);
    // A longer shape: each end is computed from its neighbouring point, and the middle one never moves
    auto arrow = arrowBetween({{0, 0}, {50, 300}, {400, 100}}, target->getId(), 0);
    OneTarget targets(target.get());
    EXPECT_TRUE(reroute(*arrow, targets));
    EXPECT_EQ(arrow->getPoints()[1], P(50, 300));
    EXPECT_EQ(arrow->getPoints()[2], P(400, 100));
    const P start = arrow->getPoints()[0];
    EXPECT_NEAR(lineDistance(start, {50, 300}, target->getFrame().centre), 0.0, TOL);
    EXPECT_NEAR(distanceToOutline(*target->getOutline(), start), BINDING_GAP + 1.0, TOL);
    EXPECT_FALSE(reroute(*arrow, targets));

    // Both ends of a three-point shape: each from its own neighbour
    auto other = closed(ShapeKind::Ellipse, {400, 100}, 40, 40, 0, 2.0);
    auto both = arrowBetween({{0, 0}, {250, 300}, {5, 5}}, target->getId(), other->getId());
    class Two final: public BindingTargets {
    public:
        Two(const Shape* a, const Shape* b): a(a), b(b) {}
        const Element* find(ShapeId id) const override { return id == a->getId() ? a : id == b->getId() ? b : nullptr; }

    private:
        const Shape *a, *b;
    } two(target.get(), other.get());
    EXPECT_TRUE(reroute(*both, two));
    EXPECT_EQ(both->getPoints()[1], P(250, 300));
    EXPECT_NEAR(lineDistance(both->getPoints()[0], {250, 300}, target->getFrame().centre), 0.0, TOL);
    EXPECT_NEAR(lineDistance(both->getPoints()[2], {250, 300}, other->getFrame().centre), 0.0, TOL);
    EXPECT_FALSE(reroute(*both, two));
}

TEST(ShapeBinding, DormantKeepsPoint) {
    auto arrow = arrowBetween({{5, 5}, {80, 90}}, 0xdead, 0xbeef);
    Layer layer;
    // A target of another layer, one that is not closed and one that draws nothing are not targets either
    auto invisible = closed(ShapeKind::Rectangle, {80, 90}, 40, 40, 0);
    ShapeStyle hidden = invisible->getStyle();
    hidden.opacity = 0.0;
    invisible->setStyle(hidden);
    arrow->setBinding(ShapeEnd::End, {invisible->getId()});
    Shape* arrowPtr = arrow.get();
    const ShapeId invisibleId = invisible->getId();
    layer.addElement(xoj::test::writeTo(layer), std::move(invisible));
    layer.addElement(xoj::test::writeTo(layer), std::move(arrow));

    EXPECT_FALSE(reroute(*arrowPtr, LayerBindingTargets(layer)));
    EXPECT_TRUE(rerouteBindings(layer, LayerBindingTargets(layer)).empty());
    EXPECT_EQ(arrowPtr->getPoints()[0], P(5, 5));
    EXPECT_EQ(arrowPtr->getPoints()[1], P(80, 90));
    // The bindings stay in memory
    EXPECT_EQ(arrowPtr->getBinding(ShapeEnd::Start).target, 0xdeadU);
    EXPECT_EQ(arrowPtr->getBinding(ShapeEnd::End).target, invisibleId);
}

TEST(ShapeBinding, DormantEndCountsAsFreeForTheOther) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0, 2.0);
    auto arrow = arrowBetween({{0, 0}, {300, 100}}, target->getId(), 0xdead);
    OneTarget targets(target.get());
    EXPECT_TRUE(reroute(*arrow, targets));
    // The end is dormant: it stays, and the start aims at it, not at a centre
    EXPECT_EQ(arrow->getPoints()[1], P(300, 100));
    EXPECT_NEAR(arrow->getPoints()[0].y, 100.0, TOL);
    EXPECT_GT(arrow->getPoints()[0].x, 130.0);
}

TEST(ShapeBinding, DropDormantClearsBindingsWithoutATarget) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0);
    auto arrow = arrowBetween({{0, 0}, {300, 100}}, target->getId(), 0xdead);
    OneTarget targets(target.get());
    dropDormant({arrow.get()}, targets);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, target->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
}

TEST(ShapeBinding, RerouteBindingsReturnsOldAndNewExtents) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0, 2.0);
    Layer layer;
    auto arrow = arrowBetween({{400, 100}, {300, 100}}, 0, target->getId());
    Shape* arrowPtr = arrow.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(target));
    layer.addElement(xoj::test::writeTo(layer), std::move(arrow));
    const Range before(arrowPtr->getBoundingBox());
    const Range changed = rerouteBindings(layer, LayerBindingTargets(layer));
    const Range after(arrowPtr->getBoundingBox());
    EXPECT_FALSE(changed.empty());
    EXPECT_LE(changed.minX, std::min(before.minX, after.minX));
    EXPECT_GE(changed.maxX, std::max(before.maxX, after.maxX));
}

TEST(ShapeBinding, SelfBoundThreePointAimsFromNeighbours) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0, 2.0);
    auto loop = arrowBetween({{0, 0}, {100, 240}, {200, 200}}, target->getId(), target->getId());
    OneTarget targets(target.get());
    EXPECT_TRUE(reroute(*loop, targets));
    EXPECT_EQ(loop->getPoints()[1], P(100, 240));
    const double gap = BINDING_GAP + 1.0;
    EXPECT_NEAR(distanceToOutline(*target->getOutline(), loop->getPoints()[0]), gap, TOL);
    EXPECT_NEAR(distanceToOutline(*target->getOutline(), loop->getPoints()[2]), gap, TOL);
    EXPECT_NEAR(lineDistance(loop->getPoints()[0], {100, 240}, target->getFrame().centre), 0.0, TOL);
    EXPECT_NEAR(lineDistance(loop->getPoints()[2], {100, 240}, target->getFrame().centre), 0.0, TOL);
    // Rerouting again is a no-op
    EXPECT_FALSE(reroute(*loop, targets));
}

TEST(ShapeBinding, SelfBoundFourPointAimsIndependentlyFromNeighbours) {
    auto target = closed(ShapeKind::Rectangle, {100, 100}, 60, 40, 0, 2.0);
    auto loop = arrowBetween({{0, 0}, {40, 220}, {180, 240}, {200, 200}}, target->getId(), target->getId());
    OneTarget targets(target.get());
    EXPECT_TRUE(reroute(*loop, targets));
    EXPECT_EQ(loop->getPoints()[1], P(40, 220));
    EXPECT_EQ(loop->getPoints()[2], P(180, 240));
    const double gap = BINDING_GAP + 1.0;
    EXPECT_NEAR(distanceToOutline(*target->getOutline(), loop->getPoints()[0]), gap, TOL);
    EXPECT_NEAR(distanceToOutline(*target->getOutline(), loop->getPoints()[3]), gap, TOL);
    EXPECT_NEAR(lineDistance(loop->getPoints()[0], {40, 220}, target->getFrame().centre), 0.0, TOL);
    EXPECT_NEAR(lineDistance(loop->getPoints()[3], {180, 240}, target->getFrame().centre), 0.0, TOL);
    EXPECT_GT(lineDistance(loop->getPoints()[0], {180, 240}, target->getFrame().centre), 1.0);
    EXPECT_GT(lineDistance(loop->getPoints()[3], {40, 220}, target->getFrame().centre), 1.0);
    EXPECT_FALSE(reroute(*loop, targets));
}

TEST(ShapeBinding, TextElementBindingGeometryAndReroute) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 14));
    t->setText("Node");
    t->move(100, 100);
    const auto geom = bindTargetGeometry(*t);
    ASSERT_TRUE(geom.has_value());
    EXPECT_EQ(geom->id, t->getId());
    EXPECT_DOUBLE_EQ(geom->strokeWidth, 0.0);
    EXPECT_EQ(geom->outline.pts.size(), 4U);

    // Empty text is not bindable
    Text empty;
    EXPECT_FALSE(bindTargetGeometry(empty).has_value());

    // Bound arrow from a Text box to a closed Shape lands on padded text box + BINDING_GAP
    Layer layer;
    auto box = closed(ShapeKind::Rectangle, {400, 100}, 60, 40, 0, 2.0);
    auto arrow = arrowBetween({{0, 0}, {5, 5}}, t->getId(), box->getId());
    Text* textPtr = t.get();
    Shape* arrowPtr = arrow.get();
    layer.addElement(xoj::test::writeTo(layer), std::move(t));
    layer.addElement(xoj::test::writeTo(layer), std::move(box));
    layer.addElement(xoj::test::writeTo(layer), std::move(arrow));

    const Range changed = rerouteBindings(layer, LayerBindingTargets(layer));
    EXPECT_FALSE(changed.empty());
    EXPECT_NEAR(distanceToOutline(geom->outline, arrowPtr->getPoints().front()), BINDING_GAP, TOL);
    EXPECT_FALSE(containsPoint(geom->outline, arrowPtr->getPoints().front()));

    // Moving the text box moves the arrow start with it
    const auto oldStart = arrowPtr->getPoints().front();
    textPtr->move(0, 60);
    EXPECT_FALSE(rerouteBindings(layer, LayerBindingTargets(layer)).empty());
    EXPECT_GT(arrowPtr->getPoints().front().y, oldStart.y + 40.0);
    EXPECT_FALSE(reroute(*arrowPtr, LayerBindingTargets(layer)));
}

TEST(ShapeBinding, WideTextPerimeterAnchorsStayDistinctAndFollowTransforms) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 14));
    t->setText("A very wide label for perimeter anchor testing");
    t->move(100, 100);
    const auto geom = bindTargetGeometry(*t);
    ASSERT_TRUE(geom.has_value());
    ASSERT_GT(geom->halfWidth, geom->halfHeight * 2.0);

    const double x0 = geom->centre.x - geom->halfWidth;
    const double x1 = geom->centre.x + geom->halfWidth;
    const double y0 = geom->centre.y - geom->halfHeight;
    const double y1 = geom->centre.y + geom->halfHeight;

    const std::vector<P> cursors = {
            {x0, geom->centre.y},               // left
            {x0 + geom->halfWidth * 0.25, y0},  // top-left
            {x1 - geom->halfWidth * 0.25, y0},  // top-right
            {x1, geom->centre.y},               // right
            {x0 + geom->halfWidth * 0.25, y1},  // bottom-left
    };

    std::vector<P> anchors;
    std::vector<P> landings;
    for (const P& c: cursors) {
        const P a = computeAnchor(*t, c);
        const P l = anchoredBoundPoint(*t, a);
        EXPECT_NEAR(distanceToOutline(geom->outline, l), BINDING_GAP, TOL);
        EXPECT_FALSE(containsPoint(geom->outline, l));
        anchors.push_back(a);
        landings.push_back(l);
    }
    // All 5 landings must be distinct (not collapsing to a single center point)
    for (size_t i = 0; i < landings.size(); ++i) {
        for (size_t j = i + 1; j < landings.size(); ++j) {
            EXPECT_GT(landings[i].distance(landings[j]), 5.0) << "i=" << i << " j=" << j;
        }
    }

    // Bind arrow to top-left anchor; moving and rotating text keeps endpoint at anchored perimeter gap
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {300, 0}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {t->getId(), anchors[1]});
    OneTarget targets(t.get());
    EXPECT_TRUE(reroute(*arrow, targets));
    EXPECT_NEAR(arrow->getPoints().front().distance(landings[1]), 0.0, TOL);

    t->move(40, -25);
    EXPECT_TRUE(reroute(*arrow, targets));
    const auto movedGeom = bindTargetGeometry(*t);
    ASSERT_TRUE(movedGeom.has_value());
    EXPECT_NEAR(arrow->getPoints().front().distance(landings[1] + P{40, -25}), 0.0, TOL);

    t->rotate(movedGeom->centre.x, movedGeom->centre.y, PI / 4.0);
    EXPECT_TRUE(reroute(*arrow, targets));
    const auto rotGeom = bindTargetGeometry(*t);
    ASSERT_TRUE(rotGeom.has_value());
    EXPECT_NEAR(rotGeom->angle, PI / 4.0, 1e-4);
    EXPECT_NEAR(distanceToOutline(rotGeom->outline, arrow->getPoints().front()), BINDING_GAP, TOL);
    EXPECT_FALSE(containsPoint(rotGeom->outline, arrow->getPoints().front()));
}

namespace {
std::string makeTestPngBytes(int w, int h) {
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

TEST(ShapeBinding, TexImagePerimeterAnchorsAndTransforms) {
    TexImage empty;
    EXPECT_FALSE(bindTargetGeometry(empty).has_value());

    auto tex = std::make_unique<TexImage>();
    tex->setText("x^2 + y^2 = r^2");
    ASSERT_TRUE(tex->loadData(makeTestPngBytes(120, 40)));
    tex->move(100, 100);

    const auto geom = bindTargetGeometry(*tex);
    ASSERT_TRUE(geom.has_value());
    EXPECT_EQ(geom->id, tex->getId());
    EXPECT_DOUBLE_EQ(geom->strokeWidth, 0.0);
    EXPECT_NEAR(geom->halfWidth, 60.0 + TEXT_BINDING_PAD, TOL);
    EXPECT_NEAR(geom->halfHeight, 20.0 + TEXT_BINDING_PAD, TOL);

    const P leftAnchor = computeAnchor(*tex, {geom->centre.x - geom->halfWidth, geom->centre.y});
    const P topAnchor = computeAnchor(*tex, {geom->centre.x, geom->centre.y - geom->halfHeight});
    const P rightAnchor = computeAnchor(*tex, {geom->centre.x + geom->halfWidth, geom->centre.y});
    const P bottomAnchor = computeAnchor(*tex, {geom->centre.x, geom->centre.y + geom->halfHeight});

    const std::vector<P> landings{anchoredBoundPoint(*tex, leftAnchor), anchoredBoundPoint(*tex, topAnchor),
                                  anchoredBoundPoint(*tex, rightAnchor), anchoredBoundPoint(*tex, bottomAnchor)};
    for (const P& l: landings) {
        EXPECT_NEAR(distanceToOutline(geom->outline, l), BINDING_GAP, TOL);
        EXPECT_FALSE(containsPoint(geom->outline, l));
    }
    for (size_t i = 0; i < landings.size(); ++i) {
        for (size_t j = i + 1; j < landings.size(); ++j) {
            EXPECT_GT(landings[i].distance(landings[j]), 20.0);
        }
    }

    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {300, 0}}, Color(0x000000U), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {tex->getId(), rightAnchor});
    OneTarget targets(tex.get());
    EXPECT_TRUE(reroute(*arrow, targets));
    EXPECT_NEAR(arrow->getPoints().front().distance(landings[2]), 0.0, TOL);

    tex->scale(geom->centre.x, geom->centre.y, 1.5, 2.0, 0.0, false);
    tex->rotate(geom->centre.x, geom->centre.y, PI / 3.0);
    EXPECT_TRUE(reroute(*arrow, targets));
    const auto xformedGeom = bindTargetGeometry(*tex);
    ASSERT_TRUE(xformedGeom.has_value());
    EXPECT_NEAR(xformedGeom->halfWidth, (60.0 + TEXT_BINDING_PAD) * 1.5, 1e-4);
    EXPECT_NEAR(xformedGeom->halfHeight, (20.0 + TEXT_BINDING_PAD) * 2.0, 1e-4);
    EXPECT_NEAR(xformedGeom->angle, PI / 3.0, 1e-4);
    EXPECT_NEAR(distanceToOutline(xformedGeom->outline, arrow->getPoints().front()), BINDING_GAP, TOL);
}

TEST(ShapeBinding, ImagePerimeterAnchorsZeroInnerPadAndGuards) {
    Image empty;
    EXPECT_FALSE(bindTargetGeometry(empty).has_value());

    Image zeroSized;
    zeroSized.setNaturalSize({0.0, 0.0});
    EXPECT_FALSE(bindTargetGeometry(zeroSized).has_value());

    auto img = std::make_unique<Image>();
    img->setImage(makeTestPngBytes(100, 60));
    // Before decoding/naturalSize is known, bindTargetGeometry returns nullopt without triggering decode.
    EXPECT_FALSE(bindTargetGeometry(*img).has_value());
    EXPECT_FALSE(img->isDecoded());

    img->setNaturalSize({100.0, 60.0});
    img->move(200, 150);
    const auto geom = bindTargetGeometry(*img);
    ASSERT_TRUE(geom.has_value());
    EXPECT_EQ(geom->id, img->getId());
    EXPECT_DOUBLE_EQ(geom->strokeWidth, 0.0);
    // Zero inner pad: exact image bounds
    EXPECT_NEAR(geom->halfWidth, 50.0, TOL);
    EXPECT_NEAR(geom->halfHeight, 30.0, TOL);

    const P left = anchoredBoundPoint(*img, computeAnchor(*img, {200, 180}));
    const P top = anchoredBoundPoint(*img, computeAnchor(*img, {250, 150}));
    const P right = anchoredBoundPoint(*img, computeAnchor(*img, {300, 180}));
    const P bottom = anchoredBoundPoint(*img, computeAnchor(*img, {250, 210}));
    EXPECT_NEAR(left.x, 200.0 - BINDING_GAP, TOL);
    EXPECT_NEAR(right.x, 300.0 + BINDING_GAP, TOL);
    EXPECT_NEAR(top.y, 150.0 - BINDING_GAP, TOL);
    EXPECT_NEAR(bottom.y, 210.0 + BINDING_GAP, TOL);

    // Zero-scale collapses halfWidth/halfHeight -> nullopt
    img->scale(250, 180, 0.0, 1.0, 0.0, false);
    EXPECT_FALSE(bindTargetGeometry(*img).has_value());
}
