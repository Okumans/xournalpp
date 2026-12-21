#include <cmath>    // for abs
#include <cstring>  // for memcpy
#include <limits>   // for numeric_limits
#include <memory>   // for unique_ptr
#include <string>   // for string

#include <glib.h>  // for GString
#include <gtest/gtest.h>

#include "model/Font.h"
#include "model/Shape.h"
#include "model/ShapeLabelLayout.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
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
std::string corruptedShapeBytes(int kind, int corners, int startHead, int endHead, double opacity = 1.0,
                                int pathMode = static_cast<int>(PathMode::Curved)) {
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
    // The two bindings (each "_l" + 8 bytes) and the label flag ("_i" + 4 bytes) sit between the opacity and the end of
    // the object
    constexpr size_t labelFlag = 20 + 6;
    put(bytes.size() - labelFlag - 34, corners);
    put(bytes.size() - labelFlag - 28, startHead);
    put(bytes.size() - labelFlag - 22, endHead);
    put(bytes.size() - labelFlag - 16, pathMode);
    std::memcpy(&bytes[bytes.size() - labelFlag - 10], &opacity, sizeof(double));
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
    auto r = readBytes(corruptedShapeBytes(static_cast<int>(ShapeKind::Arrow), 7, -3, 1000, 1.0, 42));
    EXPECT_EQ(r->getKind(), ShapeKind::Arrow);
    EXPECT_EQ(r->getStyle().corners, ShapeStyle().corners);
    EXPECT_EQ(r->getStyle().startHead, ArrowHead::None);
    EXPECT_EQ(r->getStyle().endHead, ArrowHead::None);
    EXPECT_EQ(r->getStyle().pathMode, ShapeStyle().pathMode);

    auto neg = readBytes(corruptedShapeBytes(static_cast<int>(ShapeKind::Arrow), 0, 0, 0, 1.0, -5));
    EXPECT_EQ(neg->getStyle().pathMode, ShapeStyle().pathMode);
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

namespace {
std::unique_ptr<Text> makeLabel(const std::string& text, double fontSize = 12) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", fontSize));
    t->setAlignment(TextAlignment::CENTER);
    t->setColor(Color(0x000000U));
    t->setText(text);
    return t;
}

double rotationOf(const Text& t) { return std::atan2(t.getTransformation().yx, t.getTransformation().xx); }
}  // namespace

TEST(Shape, LabelGrowsBoxNeverShrinks) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 20, 0}, Color(0xff0000U), styleOfWidth(2));
    EXPECT_EQ(s->getLabel(), nullptr);
    s->setLabel(makeLabel("one\ntwo\nthree"));
    ASSERT_NE(s->getLabel(), nullptr);

    const double textH = s->getLabel()->getNaturalSize().height;
    EXPECT_GT(textH, 30);  // three lines
    EXPECT_NEAR(s->getFrame().height, heightToFit(ShapeKind::Rectangle, textH), 1e-6);
    EXPECT_GT(s->getFrame().height, 20);
    EXPECT_DOUBLE_EQ(s->getFrame().centre.y, 50);  // grows about the centre
    EXPECT_DOUBLE_EQ(s->getFrame().width, 80);
    EXPECT_NEAR(s->getLabel()->getWrap(), 80 - 2 * LABEL_PADDING, 1e-9);

    const double grown = s->getFrame().height;
    s->setLabel(nullptr);
    EXPECT_EQ(s->getLabel(), nullptr);
    EXPECT_DOUBLE_EQ(s->getFrame().height, grown);

    // An empty text is no label either
    s->setLabel(makeLabel(""));
    EXPECT_EQ(s->getLabel(), nullptr);
}

TEST(Shape, LabelDoesNotGrowAShapeItFitsIn) {
    auto s = Shape::makeClosed(ShapeKind::Ellipse, {{100, 50}, 200, 120, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("hello"));
    EXPECT_DOUBLE_EQ(s->getFrame().height, 120);
    EXPECT_NEAR(s->getLabel()->getWrap(), 200 / std::sqrt(2.0), 1e-9);
}

TEST(Shape, LabelStaysCentredWhenMovedAndShapeFramesAreResized) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 40, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("hi"));
    auto centreOf = [](const Shape& sh) {
        const auto& t = *sh.getLabel();
        return t.getTransformation() * P(t.getWrap() / 2, t.getNaturalSize().height / 2);
    };
    EXPECT_NEAR(centreOf(*s).x, 100, 1e-6);
    EXPECT_NEAR(centreOf(*s).y, 50, 1e-6);
    s->move(10, -5);
    EXPECT_NEAR(centreOf(*s).x, 110, 1e-6);
    EXPECT_NEAR(centreOf(*s).y, 45, 1e-6);
    s->setFrame({{20, 30}, 60, 40, 0});
    EXPECT_NEAR(centreOf(*s).x, 20, 1e-6);
    EXPECT_NEAR(centreOf(*s).y, 30, 1e-6);
    EXPECT_NEAR(s->getLabel()->getWrap(), 48, 1e-9);
}

TEST(Shape, LabelFollowsRotateAndScale) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 40, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("hello world", 14));
    EXPECT_NEAR(rotationOf(*s->getLabel()), 0, 1e-9);
    EXPECT_NEAR(s->getLabelBox().angle, 0, 1e-9);

    s->rotate(100, 50, PI / 2);
    EXPECT_NEAR(s->getLabelBox().angle, PI / 2, 1e-9);
    EXPECT_NEAR(rotationOf(*s->getLabel()), PI / 2, 1e-9);
    EXPECT_DOUBLE_EQ(s->getLabel()->getFontSize(), 14);

    auto u = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 40, 0}, Color(0xff0000U), styleOfWidth(2));
    u->setLabel(makeLabel("hello world", 14));
    const double w0 = u->getLabel()->getWrap();
    u->scale(100, 50, 2, 1, 0, false);
    EXPECT_NEAR(u->getFrame().width, 160, 1e-6);
    EXPECT_GT(u->getLabel()->getWrap(), w0);
    EXPECT_NEAR(u->getLabel()->getWrap(), 160 - 2 * LABEL_PADDING, 1e-9);
    EXPECT_DOUBLE_EQ(u->getLabel()->getFontSize(), 14);
}

TEST(Shape, LabelOfALinearShapeSitsAtTheMidpointAndStaysUpright) {
    auto s = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {100, 0}, {100, 100}}, Color(0xff0000U), ShapeStyle{});
    s->setLabel(makeLabel("go"));
    const auto box = s->getLabelBox();
    EXPECT_NEAR(box.centre.x, 100, 1e-6);
    EXPECT_NEAR(box.centre.y, 0, 1e-6);
    EXPECT_DOUBLE_EQ(s->getLabel()->getWrap(), LINEAR_LABEL_MAX_WIDTH);

    s->rotate(0, 0, PI / 2);
    EXPECT_NEAR(s->getLabelBox().centre.x, 0, 1e-6);
    EXPECT_NEAR(s->getLabelBox().centre.y, 100, 1e-6);
    EXPECT_NEAR(rotationOf(*s->getLabel()), 0, 1e-9);  // the text does not turn with a line

    const auto before = s->getBoundingBox();
    s->move(50, 0);
    EXPECT_NEAR(s->getBoundingBox().x, before.x + 50, 1e-6);
}

TEST(Shape, LabelWidensTheBoundingBox) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 40, 20, 0}, Color(0xff0000U), styleOfWidth(2));
    auto b = s->getBoundingBox();
    s->setLabel(makeLabel("a very long unbreakablewordthatdoesnotfit"));
    auto grown = s->getBoundingBox();
    EXPECT_LE(grown.x, b.x);
    EXPECT_GE(grown.width, b.width);
    EXPECT_GE(grown.height, b.height);
}

TEST(Shape, LabelSurvivesCloneAndSerialize) {
    auto s = Shape::makeClosed(ShapeKind::Diamond, {{100, 50}, 120, 60, 0.3}, Color(0xff0000U), styleOfWidth(2));
    auto label = makeLabel("kept");
    label->setColor(Color(0x336699U));
    s->setLabel(std::move(label));

    auto c = s->clone();
    auto* cs = static_cast<Shape*>(c.get());
    ASSERT_NE(cs->getLabel(), nullptr);
    EXPECT_NE(cs->getLabel(), s->getLabel());  // deep copy
    EXPECT_EQ(cs->getLabel()->getText(), "kept");
    EXPECT_EQ(cs->getLabel()->getColor(), Color(0x336699U));
    EXPECT_NEAR(cs->getLabel()->getWrap(), 60, 1e-9);
    EXPECT_TRUE(cs->getLabel()->getTransformation() == s->getLabel()->getTransformation());
    // Changing the copy leaves the original alone
    cs->setLabel(nullptr);
    EXPECT_NE(s->getLabel(), nullptr);

    Shape copy(*s);
    ASSERT_NE(copy.getLabel(), nullptr);
    EXPECT_EQ(copy.getLabel()->getText(), "kept");

    auto r = roundTrip(*s);
    ASSERT_NE(r->getLabel(), nullptr);
    EXPECT_EQ(r->getLabel()->getText(), "kept");
    EXPECT_EQ(r->getLabel()->getColor(), Color(0x336699U));
    EXPECT_EQ(r->getLabel()->getFontSize(), s->getLabel()->getFontSize());
    EXPECT_EQ(r->getLabel()->getAlign(), TextAlignment::CENTER);
    EXPECT_NEAR(r->getLabel()->getWrap(), 60, 1e-9);
    EXPECT_NEAR(rotationOf(*r->getLabel()), 0.3, 1e-9);
    EXPECT_DOUBLE_EQ(r->getFrame().height, s->getFrame().height);

    auto none = roundTrip(*Shape::makeLinear(ShapeKind::Line, {{0, 0}, {5, 5}}, Color(0xff0000U), ShapeStyle{}));
    EXPECT_EQ(none->getLabel(), nullptr);
}

TEST(Shape, LabelKeepsStyleRunsThroughCloneAndSerialize) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 120, 60, 0}, Color(0xff0000U), styleOfWidth(2));
    auto label = makeLabel("bold plain");
    label->setBold(0, 4, true);
    ASSERT_EQ(label->getStyleRuns().size(), 1u);
    s->setLabel(std::move(label));
    EXPECT_EQ(static_cast<Shape*>(s->clone().get())->getLabel()->getStyleRuns().size(), 1u);
    EXPECT_EQ(roundTrip(*s)->getLabel()->getStyleRuns().size(), 1u);
}

TEST(Shape, LabelEditingFlag) {
    auto s = rect();
    EXPECT_FALSE(s->isLabelInEditing());
    s->setLabelInEditing(true);
    EXPECT_TRUE(s->isLabelInEditing());
    EXPECT_FALSE(Shape(*s).isLabelInEditing());
}

namespace {
/// Serializes the shape and overwrites the first occurrence of the double `from` with `to`
std::string bytesWithDoubleReplaced(const Shape& s, double from, double to) {
    ObjectOutputStream out(new BinObjectEncoding);
    s.serialize(out);
    GString* gs = out.stealData();
    std::string bytes(gs->str, gs->len);
    g_string_free(gs, TRUE);
    const size_t pos = bytes.find(std::string(reinterpret_cast<const char*>(&from), sizeof(from)));
    EXPECT_NE(pos, std::string::npos);
    std::memcpy(&bytes[pos], &to, sizeof(to));
    return bytes;
}
}  // namespace

TEST(Shape, ReadSerializedRejectsANonFiniteFrame) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 123.456, 77.25, 0}, Color(0xff0000U), styleOfWidth(2));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    EXPECT_THROW(readBytes(bytesWithDoubleReplaced(*s, 123.456, nan)), InputStreamException);
    EXPECT_THROW(readBytes(bytesWithDoubleReplaced(*s, 77.25, inf)), InputStreamException);
}

TEST(Shape, ReadSerializedFallsBackToTheDefaultFontForAnAbsurdLabelFontSize) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 300, 200, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("big", 777.0));
    auto r = readBytes(bytesWithDoubleReplaced(*s, 777.0, 5000.0));
    ASSERT_NE(r->getLabel(), nullptr);
    EXPECT_EQ(r->getLabel()->getFontSize(), Text().getFontSize());
}

TEST(Shape, LabelOnATinyOrNanFrameKeepsAPositiveWrapWidth) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{0, 0}, 3, 3, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("x"));
    EXPECT_GE(s->getLabel()->getWrap(), 1.0);
    EXPECT_GE(closedLabelBox(ShapeKind::Ellipse, {{0, 0}, std::numeric_limits<double>::quiet_NaN(), 10, 0}).wrapWidth,
              1.0);
}

namespace {
void expectSameFrame(const Shape& a, const Frame& f) {
    EXPECT_NEAR(a.getFrame().centre.x, f.centre.x, 1e-9);
    EXPECT_NEAR(a.getFrame().centre.y, f.centre.y, 1e-9);
    EXPECT_NEAR(a.getFrame().width, f.width, 1e-9);
    EXPECT_NEAR(a.getFrame().height, f.height, 1e-9);
    EXPECT_NEAR(a.getFrame().angle, f.angle, 1e-12);
}
}  // namespace

TEST(Shape, ScaleThenInverseScaleRestoresALabelledFrame) {
    for (const double angle: {0.0, 0.6}) {
        auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 120, 100, angle}, Color(0xff0000U),
                                   styleOfWidth(2));
        s->setLabel(makeLabel("one two three four five six seven eight"));
        ASSERT_DOUBLE_EQ(s->getFrame().height, 100);  // fits: no growth yet
        const Frame before = s->getFrame();

        // Scale within label fit: inverse scale is exact on the visible frame
        s->scale(80, 30, 1, 1.5, angle, false);
        const Frame after = s->getFrame();
        EXPECT_NEAR(after.height, 150, 1e-9);

        s->scale(80, 30, 1, 1 / 1.5, angle, false);
        expectSameFrame(*s, before);

        s->scale(80, 30, 1, 1.5, angle, false);
        expectSameFrame(*s, after);
    }
}

TEST(Shape, ChainedScalesUndoOneAtATime) {
    auto s = Shape::makeClosed(ShapeKind::Ellipse, {{100, 50}, 160, 120, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("alpha beta gamma delta epsilon zeta eta theta"));
    const Frame before = s->getFrame();
    s->scale(0, 0, 1.5, 1.5, 0, false);
    s->scale(0, 0, 1, 0.8, 0, false);
    s->scale(0, 0, 1, 1 / 0.8, 0, false);
    s->scale(0, 0, 1 / 1.5, 1 / 1.5, 0, false);
    expectSameFrame(*s, before);
}

TEST(Shape, MoveAndRotateUndoKeepALabelledFrame) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 20, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("one\ntwo\nthree"));  // grown
    const Frame grown = s->getFrame();
    s->move(13, -7);
    s->move(-13, 7);
    s->rotate(10, 20, 0.7);
    s->rotate(10, 20, -0.7);
    expectSameFrame(*s, grown);
}

TEST(Shape, SetGeometryBringsBackFrame) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 80, 100, 0}, Color(0xff0000U), styleOfWidth(2));
    s->setLabel(makeLabel("one two three four five six seven"));
    const ShapeGeometry g = s->getGeometry();
    s->scale(0, 0, 1, 0.1, 0, false);
    s->setGeometry(g);
    expectSameFrame(*s, g.frame);
}

TEST(Shape, BindingSurvivesCloneAndSerialize) {
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {10, 10}}, Color(0xff0000ffU), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {0x1111});
    arrow->setBinding(ShapeEnd::End, {0x2222});

    auto copy = arrow->clone();
    auto* clone = static_cast<Shape*>(copy.get());
    EXPECT_EQ(clone->getBinding(ShapeEnd::Start).target, 0x1111U);
    EXPECT_EQ(clone->getBinding(ShapeEnd::End).target, 0x2222U);

    auto r = roundTrip(*arrow);
    EXPECT_EQ(r->getBinding(ShapeEnd::Start).target, 0x1111U);
    EXPECT_EQ(r->getBinding(ShapeEnd::End).target, 0x2222U);

    // The geometry snapshot carries them, and puts them back
    const ShapeGeometry before = arrow->getGeometry();
    arrow->setBinding(ShapeEnd::Start, {});
    arrow->setPoints({{5, 5}, {6, 6}});
    EXPECT_NE(arrow->getGeometry(), before);
    arrow->setGeometry(before);
    EXPECT_EQ(arrow->getGeometry(), before);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, 0x1111U);

    // Closed shapes never bind
    auto closed = Shape::makeClosed(ShapeKind::Rectangle, {{10, 20}, 30, 40, 0}, Color(0xff0000U), ShapeStyle{});
    EXPECT_EQ(closed->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(roundTrip(*closed)->getBinding(ShapeEnd::End).target, 0U);
}

TEST(Shape, ReadSerializedDropsBindingsThatCanNotBeRight) {
    constexpr ShapeId SELF = ~ShapeId(0);  // stands for the id of the shape that is written
    const auto bytesWith = [](ShapeId start, ShapeId end) {
        auto s = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {10, 10}}, Color(0xff0000ffU), ShapeStyle{});
        s->setBinding(ShapeEnd::Start, {0x1111});
        s->setBinding(ShapeEnd::End, {0x2222});
        ObjectOutputStream out(new BinObjectEncoding);
        s->serialize(out);
        GString* gs = out.stealData();
        std::string bytes(gs->str, gs->len);
        g_string_free(gs, TRUE);
        const auto put = [&](ShapeId from, ShapeId to) {
            const size_t pos = bytes.find(std::string(reinterpret_cast<const char*>(&from), sizeof(from)));
            EXPECT_NE(pos, std::string::npos);
            if (to == SELF) {
                to = s->getId();
            }
            std::memcpy(&bytes[pos], &to, sizeof(to));
        };
        put(0x1111, start);
        put(0x2222, end);
        return bytes;
    };

    // Both ends on one target: the second is dropped
    auto r = readBytes(bytesWith(0x3333, 0x3333));
    EXPECT_EQ(r->getBinding(ShapeEnd::Start).target, 0x3333U);
    EXPECT_EQ(r->getBinding(ShapeEnd::End).target, 0U);

    // A binding to the shape itself is dropped
    r = readBytes(bytesWith(SELF, 0x4444));
    EXPECT_EQ(r->getBinding(ShapeEnd::Start).target, 0U);
    EXPECT_EQ(r->getBinding(ShapeEnd::End).target, 0x4444U);
    r = readBytes(bytesWith(0x4444, SELF));
    EXPECT_EQ(r->getBinding(ShapeEnd::Start).target, 0x4444U);
    EXPECT_EQ(r->getBinding(ShapeEnd::End).target, 0U);
}

TEST(Shape, ThreePointSelfBindingSurvivesCloneAndSerialize) {
    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {50, 80}, {10, 10}}, Color(0xff0000ffU), ShapeStyle{});
    arrow->setBinding(ShapeEnd::Start, {0x5555});
    arrow->setBinding(ShapeEnd::End, {0x5555});

    auto copy = arrow->clone();
    auto* clone = static_cast<Shape*>(copy.get());
    EXPECT_EQ(clone->getBinding(ShapeEnd::Start).target, 0x5555U);
    EXPECT_EQ(clone->getBinding(ShapeEnd::End).target, 0x5555U);

    auto r = roundTrip(*arrow);
    EXPECT_EQ(r->getBinding(ShapeEnd::Start).target, 0x5555U);
    EXPECT_EQ(r->getBinding(ShapeEnd::End).target, 0x5555U);
}

TEST(Shape, PathModeSerializeRoundTrip) {
    ShapeStyle sharp;
    sharp.pathMode = PathMode::Sharp;
    auto l = Shape::makeLinear(ShapeKind::Line, {{0, 0}, {50, 50}, {100, 0}}, Color(0x000000ffU), sharp);
    EXPECT_EQ(roundTrip(*l)->getStyle().pathMode, PathMode::Sharp);

    ShapeStyle curved;
    curved.pathMode = PathMode::Curved;
    auto c = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {50, 50}, {100, 0}}, Color(0x000000ffU), curved);
    EXPECT_EQ(roundTrip(*c)->getStyle().pathMode, PathMode::Curved);
}
