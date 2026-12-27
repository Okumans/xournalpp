/*
 * Xournal++
 *
 * One element of each kind, with values which all differ, and what can be seen of an element as text
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "model/Element.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Color.h"

namespace xoj::test {

using Values = std::map<std::string, std::string>;

inline std::string hex(Color c) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(static_cast<uint32_t>(c)));
    return buf;
}

inline std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

/// What differs from `before`: " key=value" for each, in the order of the keys
inline std::string diff(const Values& before, const Values& after) {
    std::string out;
    for (const auto& [key, value]: after) {
        const auto it = before.find(key);
        if (it == before.end() || it->second != value) {
            out += " " + key + "=" + value;
        }
    }
    for (const auto& [key, value]: before) {
        if (!after.count(key)) {
            out += " -" + key;
        }
    }
    return out;
}

inline std::unique_ptr<Text> kindText(const std::string& words, Color color, double size = 12) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", size));
    t->setColor(color);
    t->setText(words);
    return t;
}

/// "pen", "filled" (pen), "marker" (highlighter), "whiteout", "plain" (pen stroke without pressure), "box", "labelled"
/// (rectangle), "arrow" (with a label), "text" (with words of other looks), "line" (text of one look), "formula",
/// "link", "image"
inline ElementPtr makeElement(std::string_view name) {
    const auto stroke = [](StrokeTool tool, Color color, double width, bool pressure) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(tool);
        s->setColor(color);
        s->setWidth(width);
        s->addPoint(Point(20, 20, pressure ? 0.7 : Point::NO_PRESSURE));
        s->addPoint(Point(60, 40, pressure ? 1.1 : Point::NO_PRESSURE));
        s->addPoint(Point(90, 30, pressure ? 0.9 : Point::NO_PRESSURE));
        return s;
    };
    if (name == "pen") {
        return stroke(StrokeTool::PEN, Color(0xff101010U), 1.41, true);
    }
    if (name == "plain") {
        return stroke(StrokeTool::PEN, Color(0xff101010U), 1.41, false);
    }
    if (name == "filled") {
        auto s = stroke(StrokeTool::PEN, Color(0xff202020U), 2.26, true);
        s->setFill(200);
        s->setLineStyle(StrokeStyle::parseStyle("dash"));
        return s;
    }
    if (name == "marker") {
        return stroke(StrokeTool::HIGHLIGHTER, Color(0x7fffff00U), 8.5, false);
    }
    if (name == "whiteout") {
        return stroke(StrokeTool::ERASER, Color(0xffffffffU), 10, false);
    }
    if (name == "box") {
        ShapeStyle style;
        style.fill = Color(0x80112233U);
        return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, Color(0xff303030U), style);
    }
    if (name == "labelled") {
        auto s = Shape::makeClosed(ShapeKind::Rectangle, {{100, 200}, 80, 30, 0}, Color(0xff303030U), {});
        auto label = kindText("two words", Color(0xff404040U));
        label->setAlignment(TextAlignment::CENTER);
        label->setColorRange(0, 3, Color(0xffaa0000U));
        s->setLabel(std::move(label));
        return s;
    }
    if (name == "arrow") {
        ShapeStyle style;
        style.endHead = ArrowHead::Arrow;
        auto s = Shape::makeLinear(ShapeKind::Arrow, {{10, 300}, {210, 300}}, Color(0xff303030U), style);
        auto label = kindText("goes", Color(0xff404040U));
        label->setAlignment(TextAlignment::CENTER);
        s->setLabel(std::move(label));
        return s;
    }
    if (name == "text") {
        auto t = kindText("some words here", Color(0xff505050U));
        t->setBold(0, 4, true);
        t->setColorRange(5, 10, Color(0xff00aa00U));
        t->setAttribute(11, 15, Text::UNDERLINE, true);
        t->setHighlightRange(11, 15, Color(0x80ffe066U));
        return t;
    }
    if (name == "line") {
        return kindText("words of one look", Color(0xff101010U), 15);
    }
    if (name == "formula") {
        auto f = std::make_unique<TexImage>();
        f->setColor(Color(0xff606060U));
        f->setText("x^2");
        return f;
    }
    if (name == "link") {
        auto l = std::make_unique<Link>();
        l->setText("an old link");
        l->setFont(XojFont("Sans", 12));
        l->setColor(Color(0xff0000ffU));
        l->setLink(std::make_shared<UrlTarget>("https://example.org"));
        return l;
    }
    return std::make_unique<Image>();
}

inline std::string wordStyles(const Text& t) {
    std::string out = hex(t.getColor()) + "/" + t.getFont().asString() + "/" +
                      std::to_string(static_cast<int>(static_cast<TextAlignment::Value>(t.getAlign()))) +
                      (t.getJustify() ? "j" : "");
    for (const auto& r: t.getStyleRuns()) {
        out += "[" + std::to_string(r.start) + "-" + std::to_string(r.end) + ":" + r.font.asString() + ":" +
               (r.color ? hex(*r.color) : "-") + ":" + std::to_string(r.attributes) + ":" +
               (r.highlight ? hex(*r.highlight) : "-") + "]";
    }
    return out;
}

/// All that a property can change, under names which begin with `name`
inline void describe(const Element& e, const std::string& name, Values& v) {
    if (const auto* s = dynamic_cast<const Stroke*>(&e)) {
        v[name + ".col"] = hex(s->getColor());
        v[name + ".w"] = num(s->getWidth());
        v[name + ".fill"] = std::to_string(s->getFill());
        v[name + ".line"] = StrokeStyle::formatStyle(s->getLineStyle());
        std::string pressure;
        // (The last one draws nothing and is not saved)
        for (size_t i = 0; i + 1 < s->getPointCount(); ++i) {
            pressure += (i ? "," : "") + num(s->getPoint(i).z);
        }
        v[name + ".pr"] = pressure;
    } else if (const auto* r = dynamic_cast<const Shape*>(&e)) {
        const ShapeStyle& style = r->getStyle();
        v[name + ".col"] = hex(r->getColor());
        v[name + ".w"] = num(style.width);
        v[name + ".fill"] = style.fill ? hex(*style.fill) : "none";
        v[name + ".line"] = StrokeStyle::formatStyle(style.lineStyle);
        v[name + ".op"] = num(style.opacity);
        v[name + ".look"] = std::string(toString(style.corners)) + "," + std::string(toString(style.pathMode)) + "," +
                            std::string(toString(style.startHead)) + "," + std::string(toString(style.endHead));
        if (r->getLabel()) {
            v[name + ".label"] = wordStyles(*r->getLabel());
        }
        // Not the height itself: it depends on the font of the machine
        v[name + ".grown"] = r->isClosed() && r->getFrame().height > 41 ? "yes" : "no";
    } else if (const auto* t = dynamic_cast<const Text*>(&e)) {
        v[name + ".words"] = t->getText();
        v[name + ".style"] = wordStyles(*t);
    } else {
        v[name + ".col"] = hex(e.getColor());
    }
}

}  // namespace xoj::test
