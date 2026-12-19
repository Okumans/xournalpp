#include <cmath>    // for abs
#include <cstring>  // for memcpy
#include <limits>   // for numeric_limits
#include <memory>   // for unique_ptr
#include <string>   // for string

#include <glib.h>  // for GString
#include <gtest/gtest.h>

#include "model/Shape.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/InputStreamException.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

using namespace xoj::shape;
using P = xoj::util::Point<double>;

namespace {
constexpr double PI = 3.14159265358979323846;

ShapeStyle styleOfWidth(double w) {
    ShapeStyle s;
    s.width = w;
    s.corners = ShapeCorners::Sharp;
    return s;
}

std::unique_ptr<Shape> rect(double w = 2) {
    return Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, Color(0xff0000U), styleOfWidth(w));
}
}  // namespace

TEST(Shape, ClosedBoundsIncludeHalfWidth) {
    auto s = rect(2);
    auto b = s->getBoundingBox();
    EXPECT_NEAR(b.x, 79, 1e-9);
    EXPECT_NEAR(b.y, 39, 1e-9);
    EXPECT_NEAR(b.x + b.width, 121, 1e-9);
    EXPECT_NEAR(b.y + b.height, 61, 1e-9);
}

TEST(Shape, MoveShiftsFrameAndPoints) {
    auto s = rect();
    s->move(5, -3);
    EXPECT_NEAR(s->getFrame().centre.x, 105, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.y, 47, 1e-9);

    auto l = Shape::makeLinear(ShapeKind::Line, {{0, 0}, {10, 5}}, Color(0), styleOfWidth(1));
    l->move(5, -3);
    EXPECT_NEAR(l->getPoints()[0].x, 5, 1e-9);
    EXPECT_NEAR(l->getPoints()[0].y, -3, 1e-9);
    EXPECT_NEAR(l->getPoints()[1].x, 15, 1e-9);
    EXPECT_NEAR(l->getPoints()[1].y, 2, 1e-9);
}

TEST(Shape, RotateAboutPointRotatesFrame) {
    auto s = rect();
    s->rotate(100, 50, PI / 2);
    EXPECT_NEAR(s->getFrame().angle, PI / 2, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.x, 100, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.y, 50, 1e-9);
}

TEST(Shape, ScaleUnrotatedChangesWidthHeight) {
    auto s = rect(2);
    s->scale(80, 40, 2, 3, 0, false);
    EXPECT_NEAR(s->getFrame().width, 80, 1e-9);
    EXPECT_NEAR(s->getFrame().height, 60, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.x, 120, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.y, 70, 1e-9);
    EXPECT_NEAR(s->getStyle().width, 2 * std::sqrt(6.0), 1e-9);
}

TEST(Shape, ScaleRotatedShapeNeverSkews) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 40, 20, PI / 6}, Color(0), styleOfWidth(1));
    s->scale(0, 0, 2, 1, 0, false);
    EXPECT_GT(s->getFrame().width, 0);
    EXPECT_GT(s->getFrame().height, 0);
    // The result is a frame: its corners are mutually perpendicular
    auto c = frameCorners(s->getFrame());
    const double dot = (c[1].x - c[0].x) * (c[3].x - c[0].x) + (c[1].y - c[0].y) * (c[3].y - c[0].y);
    EXPECT_NEAR(dot, 0, 1e-6);
}

TEST(Shape, MirroredScaleKeepsPositiveSize) {
    auto s = rect(2);
    s->scale(100, 0, -1, 1, 0, false);
    EXPECT_NEAR(s->getFrame().width, 40, 1e-9);
    EXPECT_NEAR(s->getFrame().height, 20, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.x, 100, 1e-9);
    EXPECT_NEAR(s->getFrame().centre.y, 50, 1e-9);
    EXPECT_NEAR(std::cos(s->getFrame().angle), 1, 1e-9);

    auto t = rect(2);
    t->scale(0, 0, -1, 1, 0, false);
    EXPECT_NEAR(t->getFrame().width, 40, 1e-9);
    EXPECT_NEAR(t->getFrame().height, 20, 1e-9);
    EXPECT_NEAR(t->getFrame().centre.x, -100, 1e-9);
    EXPECT_NEAR(t->getFrame().centre.y, 50, 1e-9);

    auto v = rect(2);
    v->scale(0, 0, 1, -1, 0, false);
    EXPECT_NEAR(v->getFrame().width, 40, 1e-9);
    EXPECT_NEAR(v->getFrame().height, 20, 1e-9);
    EXPECT_NEAR(v->getFrame().centre.y, -50, 1e-9);

    auto l = Shape::makeLinear(ShapeKind::Line, {{10, 0}, {20, 5}}, Color(0), styleOfWidth(1));
    l->scale(0, 0, -1, 1, 0, true);
    EXPECT_NEAR(l->getPoints()[0].x, -10, 1e-9);
    EXPECT_NEAR(l->getPoints()[1].x, -20, 1e-9);
    EXPECT_NEAR(l->getStyle().width, 1, 1e-9);
}

TEST(Shape, RestoreLineWidthKeepsWidth) {
    auto s = rect(2);
    s->scale(80, 40, 2, 3, 0, true);
    EXPECT_DOUBLE_EQ(s->getStyle().width, 2);
}

TEST(Shape, DistanceUnfilledInsideIsPositive) {
    // Width 2: the nearest edge is 10 away, minus half the stroke width
    auto s = rect(2);
    EXPECT_NEAR(s->distanceTo(100, 50), 9, 1e-9);
    ShapeStyle st = styleOfWidth(0);
    auto z = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, Color(0), st);
    EXPECT_NEAR(z->distanceTo(100, 50), 10, 1e-9);

    st.fill = Color(0x80ffffffU);
    s->setStyle(st);
    EXPECT_DOUBLE_EQ(s->distanceTo(100, 50), 0);
}

TEST(Shape, CloneKeepsIdAndState) {
    auto s = rect(2);
    auto c = s->clone();
    ASSERT_EQ(c->getType(), ELEMENT_SHAPE);
    auto* cs = static_cast<Shape*>(c.get());
    EXPECT_EQ(cs->getId(), s->getId());
    EXPECT_NE(cs->getId(), 0u);
    EXPECT_EQ(cs->getKind(), s->getKind());
    EXPECT_EQ(cs->getFrame().width, s->getFrame().width);
    EXPECT_EQ(cs->getFrame().centre.x, s->getFrame().centre.x);
    EXPECT_TRUE(cs->getStyle() == s->getStyle());
    EXPECT_EQ(cs->getColor(), s->getColor());
}

namespace {
std::unique_ptr<Shape> roundTrip(const Shape& s) {
    ObjectOutputStream out(new BinObjectEncoding);
    s.serialize(out);
    GString* gs = out.stealData();
    std::string bytes(gs->str, gs->len);
    g_string_free(gs, TRUE);

    ObjectInputStream in;
    EXPECT_TRUE(in.read(bytes.data(), bytes.size()));
    auto r = std::make_unique<Shape>();
    r->readSerialized(in);
    return r;
}
}  // namespace

TEST(Shape, SerializeRoundTrip) {
    ShapeStyle st;
    st.width = 3.5;
    st.fill = Color(0x80123456U);
    st.corners = ShapeCorners::Sharp;
    auto s = Shape::makeClosed(ShapeKind::Ellipse, {{10, 20}, 30, 40, 0.5}, Color(0xff00ff00U), st);
    s->setTimestamp(1234);
    auto r = roundTrip(*s);
    EXPECT_EQ(r->getId(), s->getId());
    EXPECT_EQ(r->getKind(), ShapeKind::Ellipse);
    EXPECT_EQ(r->getFrame().centre.x, 10);
    EXPECT_EQ(r->getFrame().centre.y, 20);
    EXPECT_EQ(r->getFrame().width, 30);
    EXPECT_EQ(r->getFrame().height, 40);
    EXPECT_EQ(r->getFrame().angle, 0.5);
    EXPECT_TRUE(r->getStyle() == st);
    EXPECT_EQ(r->getColor(), s->getColor());
    EXPECT_EQ(r->getTimestamp(), 1234u);

    ShapeStyle ls;
    ls.width = 2;
    ls.startHead = ArrowHead::Arrow;
    ls.endHead = ArrowHead::Arrow;
    std::vector<double> dashes = {4, 2};
    ls.lineStyle.setDashes(std::move(dashes));
    auto l = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {10, 10}, {20, 0}}, Color(0xff0000ffU), ls);
    l->setTimestamp(77);
    auto rl = roundTrip(*l);
    EXPECT_EQ(rl->getId(), l->getId());
    EXPECT_EQ(rl->getKind(), ShapeKind::Arrow);
    ASSERT_EQ(rl->getPoints().size(), 3u);
    EXPECT_EQ(rl->getPoints()[1].x, 10);
    EXPECT_EQ(rl->getPoints()[2].x, 20);
    EXPECT_TRUE(rl->getStyle() == ls);
    EXPECT_FALSE(rl->getStyle().fill.has_value());
    EXPECT_EQ(rl->getTimestamp(), 77u);
}

namespace {
/// The serialized bytes of a shape with the given raw enum values, written over a valid stream: the integers sit at
/// known places (each int is "_i" + 4 bytes, the trailing opacity "_d" + 8 bytes; the id precedes the kind and the
/// object ends with "_}")
std::string corruptedShapeBytes(int kind, int corners, int startHead, int endHead, double opacity = 1.0) {
    auto s = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {10, 10}}, Color(0xff0000ffU), ShapeStyle{});
    ObjectOutputStream out(new BinObjectEncoding);
    s->serialize(out);
    GString* gs = out.stealData();
    std::string bytes(gs->str, gs->len);
    g_string_free(gs, TRUE);

    const ShapeId id = s->getId();
    const size_t idPos = bytes.find(std::string(reinterpret_cast<const char*>(&id), sizeof(id)));
    EXPECT_NE(idPos, std::string::npos);
    const auto put = [&](size_t pos, int value) { std::memcpy(&bytes[pos], &value, sizeof(int)); };
    put(idPos + sizeof(id) + 2, kind);
    put(bytes.size() - 28, corners);
    put(bytes.size() - 22, startHead);
    put(bytes.size() - 16, endHead);
    std::memcpy(&bytes[bytes.size() - 10], &opacity, sizeof(double));
    return bytes;
}

std::unique_ptr<Shape> readBytes(const std::string& bytes) {
    ObjectInputStream in;
    EXPECT_TRUE(in.read(bytes.data(), bytes.size()));
    auto r = std::make_unique<Shape>();
    r->readSerialized(in);
    return r;
}
}  // namespace

TEST(Shape, ReadSerializedAcceptsTheValuesItWrote) {
    auto r = readBytes(corruptedShapeBytes(static_cast<int>(ShapeKind::Line), static_cast<int>(ShapeCorners::Sharp),
                                           static_cast<int>(ArrowHead::Dot), static_cast<int>(ArrowHead::Bar)));
    EXPECT_EQ(r->getKind(), ShapeKind::Line);
    EXPECT_EQ(r->getStyle().corners, ShapeCorners::Sharp);
    EXPECT_EQ(r->getStyle().startHead, ArrowHead::Dot);
    EXPECT_EQ(r->getStyle().endHead, ArrowHead::Bar);
}

TEST(Shape, ReadSerializedRejectsAnInvalidKind) {
    EXPECT_THROW(readBytes(corruptedShapeBytes(99, 0, 0, 0)), InputStreamException);
    EXPECT_THROW(readBytes(corruptedShapeBytes(-1, 0, 0, 0)), InputStreamException);
}

TEST(Shape, ReadSerializedFallsBackToDefaultsForInvalidLookValues) {
    auto r = readBytes(corruptedShapeBytes(static_cast<int>(ShapeKind::Arrow), 7, -3, 1000));
    EXPECT_EQ(r->getKind(), ShapeKind::Arrow);
    EXPECT_EQ(r->getStyle().corners, ShapeStyle().corners);
    EXPECT_EQ(r->getStyle().startHead, ArrowHead::None);
    EXPECT_EQ(r->getStyle().endHead, ArrowHead::None);
}

TEST(Shape, SerializedOpacityRoundTrips) {
    ShapeStyle st;
    st.opacity = 0.25;
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{10, 20}, 30, 40, 0}, Color(0xff0000U), st);
    auto r = roundTrip(*s);
    EXPECT_DOUBLE_EQ(r->getStyle().opacity, 0.25);
    EXPECT_TRUE(r->getStyle() == st);

    const auto kind = static_cast<int>(ShapeKind::Arrow);
    EXPECT_DOUBLE_EQ(readBytes(corruptedShapeBytes(kind, 0, 0, 0, 0.5))->getStyle().opacity, 0.5);
    EXPECT_DOUBLE_EQ(readBytes(corruptedShapeBytes(kind, 0, 0, 0, 5.0))->getStyle().opacity, 1.0);
    EXPECT_DOUBLE_EQ(readBytes(corruptedShapeBytes(kind, 0, 0, 0, -2.0))->getStyle().opacity, 0.0);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double opacityOfNan = readBytes(corruptedShapeBytes(kind, 0, 0, 0, nan))->getStyle().opacity;
    EXPECT_GE(opacityOfNan, 0.0);
    EXPECT_LE(opacityOfNan, 1.0);
}

TEST(Shape, SettersInvalidateOutline) {
    auto s = rect();
    auto before = (*s->getOutline())[0].pts[0];
    s->setFrame({{200, 50}, 40, 20, 0});
    auto after = (*s->getOutline())[0].pts[0];
    EXPECT_NE(before.x, after.x);
    EXPECT_NEAR(s->getBoundingBox().x, 179, 1e-9);
}
