/*
 * Xournal++
 *
 * One element of every kind, with every property it can have set to something which is not the default. For the tests
 * of what saving, exporting, copying and pasting keep. Everything is fixed (ids, positions), so that the saved files
 * are the same on every run.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>

#include "model/AudioAttachment.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Matrix.h"

namespace xoj::test {

/// A 4x3 and a 2x2 PNG
inline constexpr const char* PNG_4X3 =
        "iVBORw0KGgoAAAANSUhEUgAAAAQAAAADCAIAAAA7ljmRAAAAEElEQVR42mM4IacBRww4OQD+cwypfpeNdQAAAABJRU5ErkJggg==";
inline constexpr const char* PNG_2X2 =
        "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAEElEQVR42mPgOiEHRAwQCgAZ/gPBQzGw3QAAAABJRU5ErkJggg==";

inline std::string decodeBase64(const char* text) {
    gsize size = 0;
    guchar* data = g_base64_decode(text, &size);
    std::string out(reinterpret_cast<const char*>(data), size);
    g_free(data);
    return out;
}

inline XojFont fontOf(const char* name, double size) { return XojFont(name, size); }

inline LineStyle dashes(std::vector<double> d) {
    LineStyle style;
    style.setDashes(std::move(d));
    return style;
}

inline void giveData(Element& e, const std::string& name) {
    e.setExtras(xoj::Extras({{"plugin." + name, "{\"a\":\"<&> \\\"q\\\"\"}"}, {"later", "h\xc3\xa9llo\n"}}));
}

struct AllKindsOptions {
    /// The page which the link to a page leads to
    PageId page{};
    /// A recording of the document itself, for the first stroke
    std::shared_ptr<const AudioAttachment> recording;
};

/// From the bottom of the layer to its top
inline std::vector<ElementPtr> allElementKinds(const AllKindsOptions& options = {}) {
    std::vector<ElementPtr> out;
    const auto url = std::make_shared<UrlTarget>("https://example.invalid/a?b=1&c=<2>");

    {  // A pen stroke with pressure, dashes, a fill, a link and a recording
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setColor(Color(0x123456U));
        s->setWidth(2.5);
        s->setFill(120);
        s->setStrokeCapStyle(StrokeCapStyle::BUTT);
        s->setLineStyle(dashes({6, 3, 1, 3}));
        s->addPoint(Point(10, 20, 1.5));
        s->addPoint(Point(30.125, 40, 2));
        s->addPoint(Point(50, 25.5, Point::NO_PRESSURE));
        s->setAudioFilename(u8"take.ogg");
        s->setTimestamp(4711);
        if (options.recording) {
            s->setAudioAttachment(options.recording);
        }
        s->setLink(url);
        giveData(*s, "stroke");
        out.push_back(std::move(s));
    }
    {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::HIGHLIGHTER);
        s->setColor(Color(0xffff00U));
        s->setWidth(8.5);
        s->setStrokeCapStyle(StrokeCapStyle::SQUARE);
        s->addPoint(Point(20, 60));
        s->addPoint(Point(120, 60));
        out.push_back(std::move(s));
    }
    {  // Whiteout
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::ERASER);
        s->setColor(Colors::white);
        s->setWidth(14);
        s->addPoint(Point(20, 80));
        s->addPoint(Point(80, 90));
        out.push_back(std::move(s));
    }
    {  // A turned text with styles and links in its words, which an arrow is bound to
        auto t = std::make_unique<Text>();
        t->setId(0x1001);
        t->setText("Hello bold world\nsecond <line> & more");
        t->setFont(fontOf("Serif", 17));
        t->setColor(Color(0x0000aaU));
        t->setWrap(120);
        t->setAlignment(TextAlignment::RIGHT);
        t->setJustify(true);
        t->setBold(6, 10, true);
        t->setItalic(0, 5, true);
        t->setColorRange(11, 16, Color(0xaa0000U));
        t->setHighlightRange(0, 5, Color(0xffff00U));
        t->setFontSize(17, 23, 11);
        t->setFontFamily(17, 23, "Monospace");
        t->setLinkRange(6, 10, url);
        if (options.page != PageId{}) {
            t->setLinkRange(11, 16, std::make_shared<PageTarget>(options.page));
        }
        t->setTransformation(xoj::util::Matrix{0.8, 0.6, -0.6, 0.8, {100, 120}});
        t->setAudioFilename(u8"voice.ogg");
        t->setTimestamp(12);
        giveData(*t, "text");
        out.push_back(std::move(t));
    }
    {  // Scaled without being turned: written as the old format does
        auto t = std::make_unique<Text>();
        t->setText("plain");
        t->setFont(fontOf("Sans", 12));
        t->setTransformation(xoj::util::Matrix{2, 0, 0, 2, {250, 30}});
        t->setLink(url);
        out.push_back(std::move(t));
    }
    {  // An empty text is not written
        auto t = std::make_unique<Text>();
        t->setFont(fontOf("Sans", 12));
        t->move(1, 1);
        out.push_back(std::move(t));
    }
    {
        auto i = std::make_unique<Image>();
        i->setId(0x1002);
        i->setImage(decodeBase64(PNG_4X3));
        i->setNaturalSize({4, 3});
        i->setTransformation(xoj::util::Matrix{10, 0, 0, 10, {300, 60}});
        i->setLink(url);
        giveData(*i, "image");
        out.push_back(std::move(i));
    }
    {
        auto i = std::make_unique<Image>();
        i->setImage(decodeBase64(PNG_2X2));
        i->setNaturalSize({2, 2});
        i->setTransformation(xoj::util::Matrix{0, 20, -20, 0, {420, 60}});
        out.push_back(std::move(i));
    }
    {
        auto t = std::make_unique<TexImage>();
        t->setId(0x1003);
        t->setText("x^2 < \"y\"");
        t->loadData(decodeBase64(PNG_4X3));
        t->setColor(Color(0x00aa00U));
        t->setTransformation(xoj::util::Matrix{5, 0, 0, 5, {300, 130}});
        t->setLink(url);
        giveData(*t, "tex");
        out.push_back(std::move(t));
    }
    {
        auto t = std::make_unique<TexImage>();
        t->setText("\\alpha");
        t->loadData(decodeBase64(PNG_2X2));
        t->setTransformation(xoj::util::Matrix{6, 3, -3, 6, {400, 130}});
        out.push_back(std::move(t));
    }
    {
        auto l = std::make_unique<Link>();
        l->setText("an old link <&>");
        l->setFont(fontOf("Serif", 14));
        l->setAlignment(TextAlignment::CENTER);
        l->setColor(Color(0x2222ffU));
        l->setTransformation(xoj::util::Matrix{1, 0, 0, 1, {60, 200}});
        l->setLink(url);
        giveData(*l, "link");
        out.push_back(std::move(l));
    }
    constexpr ShapeId RECTANGLE = 0x2001;
    {  // A closed shape with a label
        ShapeStyle style;
        style.width = 3;
        style.lineStyle = dashes({4, 2});
        style.fill = Color(0x66ff8800U);
        style.corners = ShapeCorners::Round;
        style.opacity = 0.625;
        auto s = Shape::makeClosed(ShapeKind::Rectangle, {{360, 250}, 120, 80, 0.25}, Color(0x440044U), style);
        s->setId(RECTANGLE);
        auto label = std::make_unique<Text>();
        label->setText("label text");
        label->setFont(fontOf("Sans", 11));
        label->setColor(Color(0x008800U));
        label->setAlignment(TextAlignment::LEFT);
        label->setBold(0, 5, true);
        giveData(*label, "label");
        s->setLabel(std::move(label));
        s->setLink(url);
        s->setAudioFilename(u8"box.ogg");
        s->setTimestamp(99);
        giveData(*s, "rectangle");
        out.push_back(std::move(s));
    }
    {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto s = Shape::makeClosed(ShapeKind::Ellipse, {{100, 300}, 60, 40, 0}, Colors::black, style);
        s->setId(0x2002);
        out.push_back(std::move(s));
    }
    {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto s = Shape::makeClosed(ShapeKind::Diamond, {{200, 300}, 50, 50, 1}, Color(0xff0000U), style);
        s->setId(0x2003);
        out.push_back(std::move(s));
    }
    {  // A line with a bend, both ends bound with anchors
        ShapeStyle style;
        style.width = 2;
        style.pathMode = PathMode::Sharp;
        auto s = Shape::makeLinear(ShapeKind::Line, {{300, 250}, {250, 350}, {130, 130}}, Color(0x009999U), style);
        s->setId(0x2004);
        s->setBinding(ShapeEnd::Start, {RECTANGLE, xoj::util::Point<double>{0.0, 0.5}});
        s->setBinding(ShapeEnd::End, {0x1001, std::nullopt});
        giveData(*s, "line");
        out.push_back(std::move(s));
    }
    {  // An arrow with a label, bound to a picture, and to something which is not there
        ShapeStyle style;
        style.startHead = ArrowHead::Dot;
        style.endHead = ArrowHead::Triangle;
        style.lineStyle = dashes({1, 2});
        auto s = Shape::makeLinear(ShapeKind::Arrow, {{450, 300}, {330, 90}}, Color(0x0000ffU), style);
        s->setId(0x2005);
        s->setBinding(ShapeEnd::Start, {0x9999, std::nullopt});
        s->setBinding(ShapeEnd::End, {0x1002, xoj::util::Point<double>{0.25, 1.0}});
        auto label = std::make_unique<Text>();
        label->setText("to");
        label->setFont(fontOf("Sans", 10));
        label->setColor(Colors::black);
        s->setLabel(std::move(label));
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace xoj::test
