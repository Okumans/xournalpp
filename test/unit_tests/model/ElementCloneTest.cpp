/*
 * Xournal++
 *
 * A copy of an element has all the element has.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <config-test.h>
#include <gtest/gtest.h>

#include "model/AudioAttachment.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/PathParameter.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Matrix.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "filesystem.h"

namespace {

const xoj::Extras EXTRAS({{"plugin.note", "{\"a\":1}"}, {"later", "héllo\n"}});

std::string bytesOf(const Element& e) {
    ObjectOutputStream out(new BinObjectEncoding());
    e.serialize(out);
    GString* raw = out.stealData();
    std::string bytes(raw->str, raw->len);
    g_string_free(raw, true);
    return bytes;
}

void expectSameElement(const Element& a, const Element& b) {
    EXPECT_EQ(a.getType(), b.getType());
    EXPECT_EQ(uint32_t(a.getColor()), uint32_t(b.getColor()));
    EXPECT_EQ(a.getBindingId(), b.getBindingId());
    ASSERT_EQ(!!a.getLink(), !!b.getLink());
    if (a.getLink()) {
        EXPECT_EQ(a.getLink()->toClipboardText(), b.getLink()->toClipboardText());
    }
    EXPECT_EQ(a.getBoundingBox().x, b.getBoundingBox().x);
    EXPECT_EQ(a.getBoundingBox().width, b.getBoundingBox().width);
    EXPECT_EQ(a.getSnappedBounds().y, b.getSnappedBounds().y);
    EXPECT_EQ(a.getSnappedBounds().height, b.getSnappedBounds().height);
    if (const auto* audio = dynamic_cast<const AudioContent*>(&a)) {
        const auto& other = dynamic_cast<const AudioContent&>(b);
        EXPECT_EQ(audio->getTimestamp(), other.getTimestamp());
        EXPECT_EQ(audio->getAudioFilename(), other.getAudioFilename());
        EXPECT_EQ(audio->getAudioAttachment(), other.getAudioAttachment());
    }
    EXPECT_EQ(a.getExtras().get(), b.getExtras().get());
    EXPECT_EQ(bytesOf(a), bytesOf(b));
}

/// Sets what every element has
void decorate(Element& e) {
    e.setColor(Color(0x123456U));
    e.setLink(linkFromClipboardText("https://example.org/a"));
    e.setExtras(EXTRAS);
    if (auto* audio = dynamic_cast<AudioContent*>(&e)) {
        audio->setAudioFilename(u8"take.ogg");
        audio->setTimestamp(4711);
    }
}

/// A copy, and what the clipboard makes of it
template <typename T>
void expectCloneIsTheSame(const T& original) {
    const ElementPtr copy = original.clone();
    ASSERT_NE(copy.get(), &original);
    expectSameElement(original, *copy);

    ObjectOutputStream out(new BinObjectEncoding());
    original.serialize(out);
    original.serialize(out);  // What follows an element is read from the right place
    GString* raw = out.stealData();
    ObjectInputStream in;
    ASSERT_TRUE(in.read(raw->str, raw->len));
    for (int i = 0; i < 2; ++i) {
        T pasted;
        pasted.readSerialized(in);
        EXPECT_EQ(pasted.getExtras().get(), original.getExtras().get());
        EXPECT_EQ(bytesOf(pasted), bytesOf(original));
    }
    g_string_free(raw, true);
}

}  // namespace

TEST(ElementClone, stroke) {
    Stroke s;
    decorate(s);
    s.setToolType(StrokeTool::HIGHLIGHTER);
    s.setWidth(3.5);
    s.setFill(120);
    s.setStrokeCapStyle(StrokeCapStyle::SQUARE);
    s.setLineStyle(LineStyle());
    s.addPoint(Point(1, 2, 0.5));
    s.addPoint(Point(30, 40, Point::NO_PRESSURE));
    expectCloneIsTheSame(s);

    const auto copy = s.cloneStroke();
    EXPECT_EQ(copy->getErasable(), nullptr);
}

TEST(ElementClone, text) {
    Text t;
    decorate(t);
    t.setId(77);
    t.setText("Hello world");
    XojFont font;
    font.setName("Serif");
    font.setSize(17);
    t.setFont(font);
    t.setWrap(80);
    t.setAlignment(TextAlignment::RIGHT);
    t.setJustify(true);
    t.setBold(0, 5, true);
    t.setTransformation(xoj::util::Matrix::TRANSLATION(10, 20));
    t.setInEditing(true);
    expectCloneIsTheSame(t);
    // No editor is open on a copy
    EXPECT_FALSE(t.cloneText()->isInEditing());
    EXPECT_EQ(t.cloneText()->getEffectiveBounds().width, t.getEffectiveBounds().width);
}

TEST(ElementClone, image) {
    Image i;
    decorate(i);
    i.setId(78);
    i.setImage(std::string("not really a picture"));
    i.setNaturalSize({40, 30});
    i.setTransformation(xoj::util::Matrix::TRANSLATION(5, 6));
    expectCloneIsTheSame(i);
}

TEST(ElementClone, texImage) {
    TexImage t;
    decorate(t);
    t.setId(79);
    t.setText("x^2");
    t.setTransformation(xoj::util::Matrix::TRANSLATION(5, 6));
    expectCloneIsTheSame(t);
}

TEST(ElementClone, link) {
    Link l;
    decorate(l);
    l.setId(80);
    l.setText("see there");
    XojFont font;
    font.setName("Serif");
    font.setSize(14);
    l.setFont(font);
    l.setAlignment(TextAlignment::CENTER);
    l.setTransformation(xoj::util::Matrix::TRANSLATION(5, 6));
    expectCloneIsTheSame(l);
}

TEST(ElementClone, shape) {
    ShapeStyle style;
    style.width = 4;
    style.fill = Color(0x80ff0000U);
    style.opacity = 0.5;
    auto closed = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 60, 0.25}, Colors::black, style);
    decorate(*closed);
    auto label = std::make_unique<Text>();
    label->setText("label");
    label->setColor(Color(0x00ff00U));
    closed->setLabel(std::move(label));
    expectCloneIsTheSame(*closed);

    auto arrow = Shape::makeLinear(ShapeKind::Arrow, {{0, 0}, {100, 50}}, Colors::black, style);
    decorate(*arrow);
    arrow->setBinding(ShapeEnd::Start, {closed->getId(), xoj::util::Point<double>{0.5, 0.25}});
    expectCloneIsTheSame(*arrow);
}

TEST(ElementClone, piecesOfAStrokeKeepTheData) {
    Stroke s;
    decorate(s);
    for (int i = 0; i < 5; ++i) {
        s.addPoint(Point(i, i));
    }
    const auto piece = s.cloneSection(PathParameter(0, 0.5), PathParameter(2, 0.5));
    EXPECT_EQ(piece->getExtras().get(), EXTRAS.get());
    Stroke straightened;
    straightened.applyStyleFrom(&s);
    EXPECT_EQ(straightened.getExtras().get(), EXTRAS.get());
}
