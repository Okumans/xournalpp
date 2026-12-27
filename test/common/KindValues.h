/*
 * Xournal++
 *
 * Every property of every kind of element, and another value for each
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "model/kinds/ElementKind.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectOutputStream.h"

#include "KindElements.h"

namespace xoj::test {

using namespace xoj::kinds;

inline const std::vector<std::string> ELEMENTS = {"pen",   "plain", "filled", "marker",  "whiteout", "box",  "labelled",
                                                  "arrow", "text",  "line",   "formula", "link",     "image"};

/// All that an element writes
inline std::string bytesOf(const Element& e) {
    e.getBoundingBox();  // A text writes its size, which it measures when somebody asks for it
    ObjectOutputStream out(new BinObjectEncoding());
    e.serialize(out);
    GString* data = out.stealData();
    std::string bytes(data->str, data->len);
    g_string_free(data, true);
    return bytes;
}

/// One good value for each type and name, which no element has
inline PropertyValue anotherValue(const Property& p) {
    if (p.name == name::CORNERS || p.name == name::PATH_MODE) {
        return "sharp";
    }
    if (p.name == name::START_HEAD || p.name == name::END_HEAD) {
        return "dot";
    }
    if (p.name == name::TEXT_ALIGNMENT) {
        return "right";
    }
    if (p.name == name::OPACITY || p.name == name::FILL_OPACITY || p.name == name::TEXT_HIGHLIGHT_OPACITY) {
        return 0.25;
    }
    switch (p.type) {
        case ValueType::BOOL:
            return true;
        case ValueType::NUMBER:
            return 7.5;
        case ValueType::STRING:
            return "Serif";
        case ValueType::COLOR:
            return Color(0xff123456U);
        case ValueType::FONT:
            return XojFont("Serif", 21);
        case ValueType::LINE_STYLE:
            return StrokeStyle::parseStyle("dot");
        case ValueType::POINTS:
            return std::vector<Point>{{1, 2}, {3, 4}, {50, 60}};
    }
    return None{};
}

/// The opacity of something which `e` does not have: it cannot be set
inline bool isOpacityOfNothing(const Property& p, const Element& e) {
    return ((p.name == name::FILL_OPACITY && kindOf(e).find(name::FILL)) || p.name == name::TEXT_HIGHLIGHT_OPACITY) &&
           p.get(e) == PropertyValue(None{});
}

template <class F>
void forEachProperty(F f) {
    for (const auto& id: ELEMENTS) {
        const auto e = makeElement(id);
        for (const Property& p: kindOf(*e).properties()) {
            if (!p.applies || p.applies(*e)) {
                SCOPED_TRACE(id + "." + std::string(p.name));
                f(*e, p);
            }
        }
    }
}

}  // namespace xoj::test
