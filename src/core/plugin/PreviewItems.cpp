#include "PreviewItems.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find
#include <cmath>      // for lround
#include <cstdint>    // for uint8_t
#include <initializer_list>
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move
#include <vector>       // for vector

#include "api/Common.h"  // for ScriptError
#include "api/Tables.h"  // for readNewElement
#include "model/Drawing.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Shape.h"
#include "model/ShapeGeometry.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"

#include "DocumentValues.h"  // for readColor, readNumber, readText

extern "C" {
#include <lua.h>
}

namespace xoj::plugin {

namespace {

std::string inQuotes(std::string_view text) { return "\"" + std::string(text) + "\""; }

/// Pushes the field, without asking a metatable. False, and nil is pushed, if there is none
bool field(lua_State* L, int table, const char* name) {
    lua_pushstring(L, name);
    return lua_rawget(L, table) != LUA_TNIL;
}

/// The table has no other names than these
void checkFields(lua_State* L, int table, std::initializer_list<std::string_view> names, const std::string& thing) {
    lua_pushnil(L);
    while (lua_next(L, table) != 0) {
        const std::string name = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "(not a text)";
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            throw ScriptError(thing + " " + inQuotes(name));
        }
        lua_pop(L, 1);
    }
}

/// Says which part of an item what `read` refuses is
template <class Read>
auto named(const std::string& part, Read read) {
    try {
        return read();
    } catch (const ScriptError& e) {
        throw ScriptError(part + ": " + e.what());
    }
}

/// A number of the table at `table`, or what is given if there is none
double optionalNumber(lua_State* L, int table, const char* name, double without) {
    double value = without;
    if (field(L, table, name)) {
        value = named(inQuotes(name), [&] { return readNumber(L, -1); });
    }
    lua_pop(L, 1);
    return value;
}

std::optional<Color> optionalColor(lua_State* L, int table, const char* name) {
    std::optional<Color> color;
    if (field(L, table, name) && !(lua_isboolean(L, -1) && !lua_toboolean(L, -1))) {
        color = named(inQuotes(name), [&] { return readColor(L, -1); });
    }
    lua_pop(L, 1);
    return color;
}

double opacity(lua_State* L, int table, const char* name) {
    const double value = optionalNumber(L, table, name, 1);
    if (value < 0 || value > 1) {
        throw ScriptError(inQuotes(name) + " is a number from 0 to 1");
    }
    return value;
}

uint8_t alphaOf(double opacity) { return static_cast<uint8_t>(std::lround(opacity * 255)); }

/// x and y of the table at the top of the stack, which is popped
xoj::util::Point<double> popPoint(lua_State* L, const std::string& what) {
    const int table = lua_gettop(L);
    if (!lua_istable(L, table) || !field(L, table, "x") || !field(L, table, "y")) {
        throw ScriptError(what + " needs x and y");
    }
    const xoj::util::Point<double> p{named(what, [&] { return readNumber(L, -2); }),
                                     named(what, [&] { return readNumber(L, -1); })};
    lua_pop(L, 3);
    return p;
}

std::vector<PathStep> readPointPath(lua_State* L, int list) {
    const size_t count = lua_rawlen(L, list);
    if (count > Drawing::MAX_PATH_STEPS) {
        throw ScriptError("\"points\" has more than " + std::to_string(Drawing::MAX_PATH_STEPS) + " points");
    }
    std::vector<PathStep> path;
    path.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
        lua_rawgeti(L, list, static_cast<lua_Integer>(i));
        const auto p = popPoint(L, "point " + std::to_string(i));
        path.push_back(i == 1 ? PathStep::move(p.x, p.y) : PathStep::line(p.x, p.y));
    }
    return path;
}

std::vector<PathStep> readStepPath(lua_State* L, int list) {
    const size_t count = lua_rawlen(L, list);
    if (count > Drawing::MAX_PATH_STEPS) {
        throw ScriptError("\"steps\" has more than " + std::to_string(Drawing::MAX_PATH_STEPS) + " steps");
    }
    std::vector<PathStep> path;
    path.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
        const std::string what = "step " + std::to_string(i);
        if (lua_rawgeti(L, list, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
            throw ScriptError(what + " must be a table such as { \"line\", x, y }");
        }
        const int step = lua_gettop(L);
        lua_rawgeti(L, step, 1);
        const std::string_view kind = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
        const size_t wanted = kind == "move" || kind == "line" ? 2 : kind == "curve" ? 6 : 0;
        if (wanted == 0 && kind != "close") {
            throw ScriptError(what + ": a step is \"move\", \"line\", \"curve\" or \"close\"");
        }
        if (lua_rawlen(L, step) != wanted + 1) {
            throw ScriptError(what + ": \"" + std::string(kind) + "\" takes " + std::to_string(wanted) + " numbers");
        }
        double n[6] = {};
        for (size_t j = 0; j < wanted; ++j) {
            lua_rawgeti(L, step, static_cast<lua_Integer>(j + 2));
            n[j] = named(what, [&] { return readNumber(L, -1); });
            lua_pop(L, 1);
        }
        if (kind == "move") {
            path.push_back(PathStep::move(n[0], n[1]));
        } else if (kind == "line") {
            path.push_back(PathStep::line(n[0], n[1]));
        } else if (kind == "curve") {
            path.push_back(PathStep::curve({n[0], n[1]}, {n[2], n[3]}, n[4], n[5]));
        } else {
            path.push_back(PathStep::close());
        }
        lua_pop(L, 2);
    }
    return path;
}

DrawingItem readPath(lua_State* L, int table) {
    checkFields(L, table, {"kind", "points", "steps", "close", "color", "lineWidth", "fill", "opacity", "fillOpacity"},
                "a path has no");
    DrawingItem item;
    const bool hasPoints = field(L, table, "points");
    const bool hasSteps = field(L, table, "steps");
    if (hasPoints == hasSteps) {
        throw ScriptError("a path needs \"points\" or \"steps\", one of the two");
    }
    const int list = hasPoints ? lua_gettop(L) - 1 : lua_gettop(L);
    if (!lua_istable(L, list)) {
        throw ScriptError(hasPoints ? "\"points\" must be a list" : "\"steps\" must be a list");
    }
    item.path = hasPoints ? readPointPath(L, list) : readStepPath(L, list);
    lua_pop(L, 2);
    if (field(L, table, "close")) {
        if (!lua_isboolean(L, -1) || hasSteps) {
            throw ScriptError("\"close\" is true or false, and goes with \"points\"");
        }
        if (lua_toboolean(L, -1) && !item.path.empty()) {
            item.path.push_back(PathStep::close());
        }
    }
    lua_pop(L, 1);
    const double whole = opacity(L, table, "opacity");
    item.stroke = optionalColor(L, table, "color");
    if (item.stroke) {
        item.stroke->alpha = alphaOf(whole);
    }
    item.fill = optionalColor(L, table, "fill");
    const double fillOpacity = opacity(L, table, "fillOpacity");
    if (item.fill) {
        item.fill->alpha = alphaOf(whole * fillOpacity);
    }
    // As a new shape
    item.width = optionalNumber(L, table, "lineWidth", ShapeStyle{}.width);
    return item;
}

DrawingItem itemOfShape(const Shape& shape) {
    const ShapeStyle& style = shape.getStyle();
    const ShapeKind kind = shape.getKind();
    if (kind != ShapeKind::Rectangle && kind != ShapeKind::Ellipse) {
        throw ScriptError("the preview draws the shapes \"rectangle\" and \"ellipse\", not " +
                          inQuotes(toString(kind)));
    }
    if (style.lineStyle.hasDashes()) {
        throw ScriptError("the preview cannot draw dashed lines (\"lineStyle\")");
    }
    DrawingItem item;
    const auto& frame = shape.getFrame();
    if (kind == ShapeKind::Ellipse) {
        item.type = DrawingItem::Type::Ellipse;
        item.box = xoj::util::Rectangle<double>{frame.centre.x - frame.width / 2, frame.centre.y - frame.height / 2,
                                                frame.width, frame.height};
    } else {
        const auto outline = xoj::shape::closedOutline(kind, frame, style.corners);
        item.path.reserve(outline.pts.size() + 1);
        for (const auto& p: outline.pts) {
            item.path.push_back(item.path.empty() ? PathStep::move(p.x, p.y) : PathStep::line(p.x, p.y));
        }
        item.path.push_back(PathStep::close());
    }
    item.width = style.width;
    Color stroke = shape.getColor();
    stroke.alpha = alphaOf(style.opacity);
    item.stroke = stroke;
    if (style.fill) {
        Color fill = *style.fill;
        fill.alpha = static_cast<uint8_t>(std::lround(fill.alpha * style.opacity));
        item.fill = fill;
    }
    return item;
}

/// What has no place in a preview is an error, as the preview and the new element would differ else
DrawingItem itemOfElement(lua_State* L, int table) {
    const ElementPtr element = api::readNewElement(L, table);
    switch (element->getType()) {
        case ELEMENT_SHAPE:
            return itemOfShape(static_cast<const Shape&>(*element));
        case ELEMENT_TEXT: {
            checkFields(L, table, {"kind", "data", "text", "x", "y", "font", "color"},
                        "the preview of a text cannot draw");
            const auto& text = static_cast<const Text&>(*element);
            DrawingItem item;
            item.type = DrawingItem::Type::Text;
            item.text = text.getText();
            item.font = text.getFont();
            Color color = text.getColor();
            color.alpha = 0xff;
            item.fill = color;
            item.box = xoj::util::Rectangle<double>{text.getOrigin().x, text.getOrigin().y, 0, 0};
            return item;
        }
        case ELEMENT_IMAGE: {
            const auto& image = static_cast<const Image&>(*element);
            const auto& matrix = image.getTransformation();
            const auto size = image.getNaturalSize();
            DrawingItem item;
            item.type = DrawingItem::Type::Image;
            item.image = image.getSharedData();
            item.box = xoj::util::Rectangle<double>{matrix.shift.x, matrix.shift.y, matrix.xx * size.width,
                                                    matrix.yy * size.height};
            return item;
        }
        default:
            throw ScriptError("the preview draws paths, shapes, texts and images");
    }
}

}  // namespace

std::optional<std::shared_ptr<const Drawing>> readPreview(lua_State* L, int index) {
    if (lua_isnil(L, index)) {
        return std::nullopt;
    }
    if (lua_isboolean(L, index) && !lua_toboolean(L, index)) {
        return std::shared_ptr<const Drawing>();
    }
    if (!lua_istable(L, index)) {
        throw ScriptError("the preview is a list of items, nil or false");
    }
    const size_t count = lua_rawlen(L, index);
    if (count == 0) {
        lua_pushnil(L);
        if (lua_next(L, index) != 0) {
            throw ScriptError("the preview is a list of items: put an item into braces, as in { item }");
        }
        return std::shared_ptr<const Drawing>();
    }
    if (count > Drawing::MAX_ITEMS) {
        throw ScriptError("a preview has at most " + std::to_string(Drawing::MAX_ITEMS) + " items");
    }
    std::vector<DrawingItem> items;
    items.reserve(count);
    std::vector<std::string> names;  ///< How each is called in a message, by what the script asked for
    names.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
        std::string where = "item " + std::to_string(i);
        try {
            if (lua_rawgeti(L, index, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
                throw ScriptError("an item is a table with a \"kind\"");
            }
            const int table = lua_gettop(L);
            if (!field(L, table, "kind") || lua_type(L, -1) != LUA_TSTRING) {
                throw ScriptError("an item needs a \"kind\", such as \"path\"");
            }
            const std::string kind = lua_tostring(L, -1);
            lua_pop(L, 1);
            where += " (" + kind + ")";
            items.push_back(kind == "path" ? readPath(L, table) : itemOfElement(L, table));
            lua_settop(L, table - 1);
            names.push_back(where);
        } catch (const ScriptError& e) {
            throw ScriptError(where + ": " + e.what());
        }
    }
    Drawing::Problem problem;
    auto drawing = Drawing::make(std::move(items), problem);
    if (!drawing) {
        throw ScriptError(problem.item ? names[*problem.item] + ": " + problem.what : problem.what);
    }
    return drawing;
}

}  // namespace xoj::plugin

#endif
