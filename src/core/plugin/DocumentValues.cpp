#include "DocumentValues.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cmath>    // for abs, isfinite
#include <cstdint>  // for uint32_t, uint8_t
#include <utility>  // for move
#include <variant>  // for visit, get_if
#include <vector>   // for vector

#include <glib.h>  // for g_utf8_validate

#include "api/Common.h"         // for ScriptError
#include "model/Font.h"         // for XojFont
#include "model/LineStyle.h"    // for LineStyle
#include "model/Point.h"        // for Point
#include "model/StrokeStyle.h"  // for StrokeStyle

namespace xoj::plugin {

using xoj::kinds::PropertyValue;
using xoj::kinds::ValueType;

namespace {
constexpr const char* MIXED_KEY = "Xournalpp_Mixed";
/// As for API 1: far beyond any page, and still harmless for what computes with it
constexpr double LARGEST = 1e9;

/// Pushes the field without asking a metatable, and tells whether there is one
bool rawField(lua_State* L, int table, const char* name) {
    table = lua_absindex(L, table);
    lua_pushstring(L, name);
    return lua_rawget(L, table) != LUA_TNIL;
}

double numberField(lua_State* L, int table, const char* name) {
    rawField(L, table, name);
    const double value = readNumber(L, -1);
    lua_pop(L, 1);
    return value;
}

XojFont readFont(lua_State* L, int index) {
    if (!lua_istable(L, index)) {
        throw ScriptError("must be a font such as { name = \"Sans Bold\", size = 12 }");
    }
    if (!rawField(L, index, "name")) {
        throw ScriptError("the font needs a name");
    }
    std::string name = readText(L, -1);
    lua_pop(L, 1);
    if (name.empty() || !rawField(L, index, "size")) {
        throw ScriptError("the font needs a name and a size");
    }
    lua_pop(L, 1);
    return XojFont(std::move(name), numberField(L, index, "size"));
}

LineStyle readLineStyle(lua_State* L, int index) {
    const std::string text = readText(L, index);
    LineStyle style = StrokeStyle::parseStyle(text);
    if (!style.hasDashes() && text != "plain") {
        throw ScriptError("\"" + text +
                          "\" is no line style: they are \"plain\", \"dash\", \"dashdot\", \"dot\", and dashes of your "
                          "own such as \"cust: 6 3\"");
    }
    return style;
}

std::vector<Point> readPoints(lua_State* L, int index) {
    index = lua_absindex(L, index);
    if (!lua_istable(L, index)) {
        throw ScriptError("must be a list of points such as { { x = 1, y = 2 }, { x = 3, y = 4 } }");
    }
    const auto count = lua_rawlen(L, index);
    std::vector<Point> points;
    for (size_t i = 1; i <= count; ++i) {
        if (lua_rawgeti(L, index, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
            throw ScriptError("point " + std::to_string(i) + " must be a table with x and y");
        }
        Point p(numberField(L, -1, "x"), numberField(L, -1, "y"));
        if (rawField(L, -1, "width")) {
            p.z = readNumber(L, -1);
            if (p.z < 0) {
                throw ScriptError("the width at a point must not be negative");
            }
        }
        lua_pop(L, 2);
        points.push_back(p);
    }
    return points;
}

void pushPoints(lua_State* L, const std::vector<Point>& points) {
    lua_createtable(L, static_cast<int>(points.size()), 0);
    lua_Integer n = 0;
    for (const Point& p: points) {
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, p.x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, p.y);
        lua_setfield(L, -2, "y");
        if (p.z != Point::NO_PRESSURE) {
            lua_pushnumber(L, p.z);
            lua_setfield(L, -2, "width");
        }
        lua_rawseti(L, -2, ++n);
    }
}

int mixedToString(lua_State* L) {
    lua_pushliteral(L, "mixed");
    return 1;
}
}  // namespace

void pushMixed(lua_State* L) {
    if (lua_getfield(L, LUA_REGISTRYINDEX, MIXED_KEY) != LUA_TNIL) {
        return;
    }
    lua_pop(L, 1);
    lua_newuserdata(L, 1);
    lua_createtable(L, 0, 2);
    pushGuarded(L, mixedToString);
    lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "xoj.document.MIXED");  // for the errors of Lua
    lua_setfield(L, -2, "__name");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    lua_setfield(L, LUA_REGISTRYINDEX, MIXED_KEY);
}

void pushColor(lua_State* L, Color color) {
    lua_pushinteger(L, static_cast<lua_Integer>(static_cast<uint32_t>(color) & 0xffffffU));
}

void pushValue(lua_State* L, const PropertyValue& value) {
    struct Push {
        lua_State* L;
        void operator()(xoj::kinds::None) const { lua_pushboolean(L, false); }
        void operator()(xoj::kinds::Mixed) const { pushMixed(L); }
        void operator()(bool on) const { lua_pushboolean(L, on); }
        void operator()(double number) const { lua_pushnumber(L, number); }
        void operator()(const std::string& text) const { lua_pushlstring(L, text.data(), text.size()); }
        void operator()(Color color) const { pushColor(L, color); }
        void operator()(const XojFont& font) const {
            lua_createtable(L, 0, 2);
            lua_pushstring(L, font.getName().c_str());
            lua_setfield(L, -2, "name");
            lua_pushnumber(L, font.getSize());
            lua_setfield(L, -2, "size");
        }
        void operator()(const LineStyle& style) const { lua_pushstring(L, StrokeStyle::formatStyle(style).c_str()); }
        void operator()(const std::vector<Point>& points) const { pushPoints(L, points); }
    };
    std::visit(Push{L}, value);
}

double readNumber(lua_State* L, int index) {
    // Not a text which looks like a number
    const double value = lua_type(L, index) == LUA_TNUMBER ? lua_tonumber(L, index) : NAN;
    if (!std::isfinite(value) || std::abs(value) > LARGEST) {
        throw ScriptError("must be a finite number");
    }
    return value;
}

std::string readText(lua_State* L, int index) {
    if (lua_type(L, index) != LUA_TSTRING) {
        throw ScriptError("must be a text");
    }
    size_t length = 0;
    const char* text = lua_tolstring(L, index, &length);
    if (!g_utf8_validate(text, static_cast<gssize>(length), nullptr)) {
        throw ScriptError("must be valid UTF-8");
    }
    return {text, length};
}

Color readColor(lua_State* L, int index, uint8_t alpha) {
    int isInteger = 0;
    const lua_Integer value = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &isInteger) : 0;
    if (!isInteger || value < 0 || value > 0xffffff) {
        throw ScriptError("must be a color such as 0xff0000, without an opacity: that is a property of its own");
    }
    Color color(static_cast<uint32_t>(value));
    color.alpha = alpha;
    return color;
}

PropertyValue readValue(lua_State* L, int index, ValueType type, const PropertyValue& now) {
    if (lua_isnil(L, index)) {
        throw ScriptError("nil is no value. (\"None\" is false)");
    }
    if (type != ValueType::BOOL && lua_isboolean(L, index) && !lua_toboolean(L, index)) {
        return xoj::kinds::None{};
    }
    switch (type) {
        case ValueType::BOOL:
            if (!lua_isboolean(L, index)) {
                throw ScriptError("must be true or false");
            }
            return lua_toboolean(L, index) != 0;
        case ValueType::NUMBER:
            return readNumber(L, index);
        case ValueType::STRING:
            return readText(L, index);
        case ValueType::COLOR: {
            const Color* color = std::get_if<Color>(&now);
            return readColor(L, index, color ? color->alpha : 0xff);
        }
        case ValueType::FONT:
            return readFont(L, index);
        case ValueType::LINE_STYLE:
            return readLineStyle(L, index);
        case ValueType::POINTS:
            return readPoints(L, index);
    }
    throw ScriptError("is no value which a script can set");
}

}  // namespace xoj::plugin

#endif
