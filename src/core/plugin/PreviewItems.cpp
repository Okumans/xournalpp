#include "PreviewItems.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find
#include <cmath>      // for lround
#include <cstdint>    // for uint8_t
#include <initializer_list>
#include <numbers>
#include <set>
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move
#include <vector>       // for vector

#include <glib.h>  // for g_utf8_make_valid

#include "api/Common.h"  // for ScriptError
#include "api/Tables.h"  // for readNewElement
#include "model/Drawing.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Shape.h"
#include "model/ShapeGeometry.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"
#include "util/raii/CStringWrapper.h"  // for OwnedCString

#include "DocumentValues.h"  // for readColor, readNumber, readText

extern "C" {
#include <lua.h>
}

namespace xoj::plugin {

namespace {

/// What a script calls a thing, for a message: short, and UTF-8 whatever its bytes are
std::string inQuotes(std::string_view text) {
    constexpr size_t LONGEST = 40;
    const xoj::util::OwnedCString valid = xoj::util::OwnedCString::assumeOwnership(
            g_utf8_make_valid(text.data(), static_cast<gssize>(std::min(text.size(), LONGEST))));
    return "\"" + std::string(valid.get()) + (text.size() > LONGEST ? "...\"" : "\"");
}

/// The text at `index`, also the bytes after a zero byte
std::string_view bytesAt(lua_State* L, int index) {
    size_t length = 0;
    const char* text = lua_tolstring(L, index, &length);
    return {text, length};
}

/// What has been read of one preview, and the group which is being read
struct Reading {
    lua_State* L;
    const ItemRules& rules;
    std::vector<DrawingItem> items{};
    std::vector<std::string> names{};  ///< How each is called in a message, by what the script asked for
    std::string name{};                ///< of the item which is being read, with the groups around it
    std::shared_ptr<const DrawingPlace> place{};
    std::string id{};  ///< inherited from enclosing group
    size_t depth = 0;  ///< how many groups are around
    /// Counted while reading: a script can name one table any number of times, also inside of itself
    size_t count = 0;
    size_t steps = 0;
    size_t textBytes = 0;
    /// Tables of paths and groups whose names have been looked at: a script can give one table many items, and going
    /// through a table which once was large takes long
    std::set<const void*> namesChecked{};

    void add(DrawingItem item) {
        item.place = place;
        if (item.id.empty()) {
            item.id = id;
        }
        items.push_back(std::move(item));
        names.push_back(name);
    }
    /// @throw ScriptError if the paths have more steps than a drawing may, with these `more`
    void checkSteps(size_t more) const {
        if (steps + more > rules.limits.steps) {
            throw ScriptError("the paths of a drawing have at most " + std::to_string(rules.limits.steps) +
                              " steps together");
        }
    }
    void takeSteps(size_t more) {
        checkSteps(more);
        steps += more;
    }
};

/// Pushes the field, without asking a metatable. False, and nil is pushed, if there is none
bool field(lua_State* L, int table, const char* name) {
    lua_pushstring(L, name);
    return lua_rawget(L, table) != LUA_TNIL;
}

/// The table has no other names than these
void checkFields(lua_State* L, int table, std::initializer_list<std::string_view> names, const std::string& thing) {
    lua_pushnil(L);
    while (lua_next(L, table) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) {
            throw ScriptError(thing + " numbered entry, only names");
        }
        const std::string_view name = bytesAt(L, -2);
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

/// Optional non-empty UTF-8 id of an item or group (empty string if nil/absent)
std::string optionalId(lua_State* L, int table) {
    std::string id;
    if (field(L, table, "id")) {
        if (lua_type(L, -1) != LUA_TSTRING) {
            lua_pop(L, 1);
            throw ScriptError("\"id\": must be a text");
        }
        const size_t length = lua_rawlen(L, -1);
        if (length == 0) {
            lua_pop(L, 1);
            throw ScriptError("\"id\" must not be empty");
        }
        if (length > Drawing::MAX_ID_BYTES) {
            lua_pop(L, 1);
            throw ScriptError("\"id\" has at most 200 bytes");
        }
        id = named(inQuotes("id"), [&] { return readText(L, -1); });
    }
    lua_pop(L, 1);
    return id;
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

/// 0xRRGGBB, or a name if the rules know names
Color colorAt(Reading& r, int index) {
    if (r.rules.colorByName && lua_type(r.L, index) == LUA_TSTRING) {
        const std::string_view name = bytesAt(r.L, index);
        if (const auto color = r.rules.colorByName(name)) {
            return *color;
        }
        throw ScriptError("there is no color " + inQuotes(name));
    }
    return readColor(r.L, index);
}

std::optional<Color> optionalColor(Reading& r, int table, const char* name) {
    lua_State* L = r.L;
    std::optional<Color> color;
    if (field(L, table, name) && !(lua_isboolean(L, -1) && !lua_toboolean(L, -1))) {
        color = named(inQuotes(name), [&] { return colorAt(r, -1); });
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

/// { x1, y1, x2, y2, ... } or { {x = , y = }, ... }
std::vector<PathStep> readPointPath(Reading& r, int list) {
    lua_State* L = r.L;
    const size_t length = lua_rawlen(L, list);
    const bool plain = length > 0 && lua_rawgeti(L, list, 1) == LUA_TNUMBER;
    if (length > 0) {
        lua_pop(L, 1);
    }
    const size_t count = plain ? (length + 1) / 2 : length;
    if (count > r.rules.limits.steps) {
        throw ScriptError("\"points\" has more than " + std::to_string(r.rules.limits.steps) + " points");
    }
    if (plain && length % 2 != 0) {
        throw ScriptError("\"points\" has an x without a y");
    }
    r.takeSteps(count);
    std::vector<PathStep> path;
    path.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
        xoj::util::Point<double> p;
        if (plain) {
            lua_rawgeti(L, list, static_cast<lua_Integer>(2 * i - 1));
            lua_rawgeti(L, list, static_cast<lua_Integer>(2 * i));
            try {
                p = {readNumber(L, -2), readNumber(L, -1)};
            } catch (const ScriptError& e) {
                throw ScriptError("point " + std::to_string(i) + ": " + e.what());
            }
            lua_pop(L, 2);
        } else {
            lua_rawgeti(L, list, static_cast<lua_Integer>(i));
            p = popPoint(L, "point " + std::to_string(i));
        }
        path.push_back(i == 1 ? PathStep::move(p.x, p.y) : PathStep::line(p.x, p.y));
    }
    return path;
}

/**
 * The arc around cx, cy from `from` to `to`, in degrees and clockwise, as curves. A line leads to its start. From a
 * larger angle to a smaller one it goes on over 360; more than a full circle is a full circle.
 */
void appendArc(std::vector<PathStep>& path, double cx, double cy, double radius, double from, double to) {
    if (radius < 0) {
        throw ScriptError("the radius of an arc must not be negative");
    }
    // A full circle is 360 or more as written. Otherwise the arc ends in the direction of `to`, and two angles which
    // are the same direction but for the rounding of their calculation give no arc, not a circle
    double sweep = to - from;
    if (sweep >= 360) {
        sweep = 360;
    } else if (sweep < 0) {
        sweep = std::fmod(sweep, 360);
        if (sweep < 0) {
            sweep += 360;
        }
        if (sweep > 360 - 1e-9) {
            sweep = 0;
        }
    }
    constexpr double RADIANS = std::numbers::pi / 180;
    double angle = std::fmod(from, 360) * RADIANS;
    const auto pointAt = [&](double a) {
        return xoj::util::Point<double>{cx + radius * std::cos(a), cy + radius * std::sin(a)};
    };
    const auto start = pointAt(angle);
    path.push_back(path.empty() ? PathStep::move(start.x, start.y) : PathStep::line(start.x, start.y));
    // An eighth of a circle for each curve is off by less than a thousandth of a pixel
    const int curves = static_cast<int>(std::ceil(sweep / 45));
    const double each = curves > 0 ? sweep * RADIANS / curves : 0;
    const double handle = 4.0 / 3 * std::tan(each / 4) * radius;
    for (int i = 0; i < curves; ++i) {
        const auto p0 = pointAt(angle);
        const auto p1 = pointAt(angle + each);
        path.push_back(PathStep::curve({p0.x - handle * std::sin(angle), p0.y + handle * std::cos(angle)},
                                       {p1.x + handle * std::sin(angle + each), p1.y - handle * std::cos(angle + each)},
                                       p1.x, p1.y));
        angle += each;
    }
}

std::vector<PathStep> readStepPath(Reading& r, int list) {
    lua_State* L = r.L;
    const size_t count = lua_rawlen(L, list);
    if (count > r.rules.limits.steps) {
        throw ScriptError("\"steps\" has more than " + std::to_string(r.rules.limits.steps) + " steps");
    }
    r.checkSteps(count);
    std::vector<PathStep> path;
    path.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
        const std::string what = "step " + std::to_string(i);
        if (lua_rawgeti(L, list, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
            throw ScriptError(what + " must be a table such as { \"line\", x, y }");
        }
        const int step = lua_gettop(L);
        lua_rawgeti(L, step, 1);
        const std::string_view kind = lua_type(L, -1) == LUA_TSTRING ? bytesAt(L, -1) : "";
        const size_t wanted = kind == "move" || kind == "line" ? 2 : kind == "curve" ? 6 : kind == "arc" ? 5 : 0;
        if (wanted == 0 && kind != "close") {
            throw ScriptError(what + ": a step is \"move\", \"line\", \"curve\", \"arc\" or \"close\"");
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
        } else if (kind == "arc") {
            named(what, [&] {
                appendArc(path, n[0], n[1], n[2], n[3], n[4]);
                return 0;
            });
            r.checkSteps(path.size());
        } else {
            path.push_back(PathStep::close());
        }
        lua_pop(L, 2);
    }
    r.takeSteps(path.size());
    return path;
}

/// x and y of the table in the field `name`, which is needed
xoj::util::Point<double> pointField(lua_State* L, int table, const char* name) {
    field(L, table, name);
    return popPoint(L, inQuotes(name));
}

/// The fill at the top of the stack, which is a table. Each stop is as opaque as its own opacity and `opacity`
std::shared_ptr<const DrawingGradient> readGradient(Reading& r, double opacityOfFill) {
    lua_State* L = r.L;
    const int table = lua_gettop(L);
    checkFields(L, table, {"from", "to", "center", "radius", "stops"}, "a gradient has no");
    auto gradient = std::make_shared<DrawingGradient>();
    const auto has = [&](const char* name) {
        const bool found = field(L, table, name);
        lua_pop(L, 1);
        return found;
    };
    gradient->radial = has("center");
    if (gradient->radial ? has("from") || has("to") || !has("radius") : has("radius") || !has("from") || !has("to")) {
        throw ScriptError("a gradient has \"from\" and \"to\", or \"center\" and \"radius\"");
    }
    if (gradient->radial) {
        gradient->from = pointField(L, table, "center");
        gradient->radius = optionalNumber(L, table, "radius", 0);
    } else {
        gradient->from = pointField(L, table, "from");
        gradient->to = pointField(L, table, "to");
    }
    field(L, table, "stops");
    const int stops = lua_gettop(L);
    const size_t count = lua_istable(L, stops) ? lua_rawlen(L, stops) : 0;
    if (count < Drawing::MIN_STOPS || count > Drawing::MAX_STOPS) {
        throw ScriptError("\"stops\" is a list of 2 to 16 stops, as in { { color = 0 }, { color = 0xffffff } }");
    }
    for (size_t i = 1; i <= count; ++i) {
        const std::string what = "stop " + std::to_string(i);
        named(what, [&] {
            if (lua_rawgeti(L, stops, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
                throw ScriptError("a stop is a table with a \"color\"");
            }
            const int stop = lua_gettop(L);
            checkFields(L, stop, {"color", "opacity", "at"}, "a stop has no");
            auto color = optionalColor(r, stop, "color");
            if (!color) {
                throw ScriptError("a stop is a table with a \"color\"");
            }
            color->alpha = alphaOf(opacityOfFill * opacity(L, stop, "opacity"));
            const double at =
                    optionalNumber(L, stop, "at", static_cast<double>(i - 1) / static_cast<double>(count - 1));
            gradient->stops.push_back({at, *color});
            lua_pop(L, 1);
            return 0;
        });
    }
    lua_pop(L, 1);
    return gradient;
}

void readPath(Reading& r, int table) {
    lua_State* L = r.L;
    if (!r.namesChecked.contains(lua_topointer(L, table))) {
        checkFields(L, table,
                    {"kind", "points", "steps", "close", "color", "lineWidth", "fill", "opacity", "fillOpacity", "id"},
                    "a path has no");
        r.namesChecked.insert(lua_topointer(L, table));
    }
    DrawingItem item;
    item.id = optionalId(L, table);
    const bool hasPoints = field(L, table, "points");
    const bool hasSteps = field(L, table, "steps");
    if (hasPoints == hasSteps) {
        throw ScriptError("a path needs \"points\" or \"steps\", one of the two");
    }
    const int list = hasPoints ? lua_gettop(L) - 1 : lua_gettop(L);
    if (!lua_istable(L, list)) {
        throw ScriptError(hasPoints ? "\"points\" must be a list" : "\"steps\" must be a list");
    }
    item.path = hasPoints ? readPointPath(r, list) : readStepPath(r, list);
    lua_pop(L, 2);
    if (field(L, table, "close")) {
        if (!lua_isboolean(L, -1) || hasSteps) {
            throw ScriptError("\"close\" is true or false, and goes with \"points\"");
        }
        if (lua_toboolean(L, -1) && !item.path.empty()) {
            r.takeSteps(1);
            item.path.push_back(PathStep::close());
        }
    }
    lua_pop(L, 1);
    const double whole = opacity(L, table, "opacity");
    item.stroke = optionalColor(r, table, "color");
    if (item.stroke) {
        item.stroke->alpha = alphaOf(whole);
    }
    const double fillOpacity = opacity(L, table, "fillOpacity");
    if (field(L, table, "fill") && lua_istable(L, -1)) {
        item.gradient = named(inQuotes("fill"), [&] { return readGradient(r, whole * fillOpacity); });
    } else {
        item.fill = optionalColor(r, table, "fill");
        if (item.fill) {
            item.fill->alpha = alphaOf(whole * fillOpacity);
        }
    }
    lua_pop(L, 1);
    // As a new shape
    item.width = optionalNumber(L, table, "lineWidth", ShapeStyle{}.width);
    r.add(std::move(item));
}

DrawingItem itemOfShape(const Shape& shape, const char* place) {
    const ShapeStyle& style = shape.getStyle();
    const ShapeKind kind = shape.getKind();
    if (kind != ShapeKind::Rectangle && kind != ShapeKind::Ellipse) {
        throw ScriptError("the " + std::string(place) + " draws the shapes \"rectangle\" and \"ellipse\", not " +
                          inQuotes(toString(kind)));
    }
    if (style.lineStyle.hasDashes()) {
        throw ScriptError("the " + std::string(place) + " cannot draw dashed lines (\"lineStyle\")");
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

/**
 * The table as readNewElement() takes it. It is the one of the script, or a copy of it at the top of the stack where
 * the rules of the drawing are put in: colors by name, and the font and color of a text which has none.
 */
int asElement(Reading& r, int table, bool isText, std::initializer_list<std::string_view> without) {
    lua_State* L = r.L;
    const auto has = [&](const char* name) {
        const bool found = field(L, table, name);
        lua_pop(L, 1);
        return found;
    };
    const auto isNamed = [&](const char* name) {
        const bool found = field(L, table, name) && lua_type(L, -1) == LUA_TSTRING;
        lua_pop(L, 1);
        return found && r.rules.colorByName;
    };
    const bool addFont = isText && r.rules.font && !has("font");
    const bool addInk = isText && r.rules.ink && !has("color");
    if (!addFont && !addInk && !isNamed("color") && !isNamed("fill") &&
        std::none_of(without.begin(), without.end(), [&](std::string_view name) { return has(name.data()); })) {
        return table;
    }
    lua_newtable(L);
    const int copy = lua_gettop(L);
    lua_pushnil(L);
    while (lua_next(L, table) != 0) {
        const bool isString = lua_type(L, -2) == LUA_TSTRING;
        const std::string_view name = isString ? bytesAt(L, -2) : "";
        if (std::find(without.begin(), without.end(), name) != without.end()) {
            lua_pop(L, 1);
            continue;
        }
        if ((name == "color" || name == "fill") && lua_type(L, -1) == LUA_TSTRING && r.rules.colorByName) {
            const Color color = named(inQuotes(name), [&] { return colorAt(r, -1); });
            lua_pop(L, 1);
            pushColor(L, color);
        }
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, copy);
    }
    if (addFont) {
        lua_createtable(L, 0, 2);
        lua_pushstring(L, r.rules.font->getName().c_str());
        lua_setfield(L, -2, "name");
        lua_pushnumber(L, r.rules.font->getSize());
        lua_setfield(L, -2, "size");
        lua_setfield(L, copy, "font");
    }
    if (addInk) {
        pushColor(L, *r.rules.ink);
        lua_setfield(L, copy, "color");
    }
    return copy;
}

/// What has no place in a preview is an error, as the preview and the new element would differ else
void readElement(Reading& r, int table) {
    lua_State* L = r.L;
    std::string itemId = optionalId(L, table);
    const ElementPtr element = api::readNewElement(L, asElement(r, table, false, {"id"}));
    switch (element->getType()) {
        case ELEMENT_SHAPE: {
            DrawingItem item = itemOfShape(static_cast<const Shape&>(*element), r.rules.place);
            item.id = std::move(itemId);
            r.takeSteps(item.path.size());
            r.add(std::move(item));
            return;
        }
        case ELEMENT_IMAGE: {
            // That of an element can be one which a drawing cannot show
            field(L, table, "image");
            api::needPixels(L, *api::toImage(L, -1));
            lua_pop(L, 1);
            const auto& image = static_cast<const Image&>(*element);
            const auto& matrix = image.getTransformation();
            const auto size = image.getNaturalSize();
            DrawingItem item;
            item.type = DrawingItem::Type::Image;
            item.id = std::move(itemId);
            item.image = image.getSharedData();
            item.box = xoj::util::Rectangle<double>{matrix.shift.x, matrix.shift.y, matrix.xx * size.width,
                                                    matrix.yy * size.height};
            r.add(std::move(item));
            return;
        }
        default:
            throw ScriptError("the " + std::string(r.rules.place) + " draws paths, shapes, texts and images");
    }
}

/// Which point of a text is at its x, y, as parts of its width and height
struct Anchor {
    std::string_view name;
    double x;
    double y;
};
constexpr Anchor ANCHORS[] = {{"top-left", 0, 0},    {"top", 0.5, 0},      {"top-right", 1, 0},
                              {"left", 0, 0.5},      {"center", 0.5, 0.5}, {"right", 1, 0.5},
                              {"bottom-left", 0, 1}, {"bottom", 0.5, 1},   {"bottom-right", 1, 1}};

void readWords(Reading& r, int table) {
    lua_State* L = r.L;
    // Before the element is made, which lays its words out
    if (field(L, table, "text") && lua_type(L, -1) == LUA_TSTRING) {
        r.textBytes += lua_rawlen(L, -1);
        if (r.textBytes > Drawing::MAX_TEXT_BYTES) {
            throw ScriptError("the texts of a drawing have at most 10000 bytes together");
        }
    }
    lua_pop(L, 1);
    // Also before: the name is copied once for each item which shows it
    if (field(L, table, "font") && lua_istable(L, -1)) {
        if (field(L, lua_gettop(L), "name") && lua_type(L, -1) == LUA_TSTRING &&
            lua_rawlen(L, -1) > Drawing::MAX_FAMILY_BYTES) {
            throw ScriptError("the font needs a name of at most 200 bytes");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    DrawingItem item;
    item.type = DrawingItem::Type::Text;
    item.id = optionalId(L, table);
    if (field(L, table, "anchor")) {
        const std::string_view name = lua_type(L, -1) == LUA_TSTRING ? bytesAt(L, -1) : "";
        const auto* found =
                std::find_if(std::begin(ANCHORS), std::end(ANCHORS), [&](const Anchor& a) { return a.name == name; });
        if (found == std::end(ANCHORS)) {
            throw ScriptError("\"anchor\" is \"top-left\", \"top\", \"top-right\", \"left\", \"center\", "
                              "\"right\", \"bottom-left\", \"bottom\" or \"bottom-right\"");
        }
        item.anchorX = found->x;
        item.anchorY = found->y;
    }
    lua_pop(L, 1);
    double width = 0;
    if (field(L, table, "width")) {
        width = named(inQuotes("width"), [&] { return readNumber(L, -1); });
        if (width <= 0) {
            throw ScriptError("\"width\" of a text is where its lines break, and above 0");
        }
    }
    lua_pop(L, 1);
    const int given = asElement(r, table, true, {"anchor", "width", "id"});
    const ElementPtr element = api::readNewElement(L, given);
    checkFields(L, given, {"kind", "data", "link", "text", "x", "y", "font", "color"},
                "the " + std::string(r.rules.place) + " of a text cannot draw");
    const auto& text = static_cast<const Text&>(*element);
    item.text = text.getText();
    item.font = text.getFont();
    Color color = text.getColor();
    color.alpha = 0xff;
    item.fill = color;
    item.box = xoj::util::Rectangle<double>{text.getOrigin().x, text.getOrigin().y, width, 0};
    r.add(std::move(item));
}

void readItems(Reading& r, int list, size_t count);

/// A group is its names and a list without a hole
void checkGroupNames(lua_State* L, int table) {
    lua_Integer entries = 0;
    lua_Integer last = 0;
    lua_pushnil(L);
    while (lua_next(L, table) != 0) {
        lua_pop(L, 1);
        if (lua_isinteger(L, -1) && lua_tointeger(L, -1) >= 1) {
            ++entries;
            last = std::max(last, lua_tointeger(L, -1));
            continue;
        }
        if (lua_type(L, -1) != LUA_TSTRING) {
            throw ScriptError("a group has no entry which is neither a name nor a place in its list");
        }
        const std::string_view name = bytesAt(L, -1);
        constexpr std::string_view FIELDS[] = {"kind", "x", "y", "scale", "angle", "clip", "id"};
        if (std::find(std::begin(FIELDS), std::end(FIELDS), name) == std::end(FIELDS)) {
            throw ScriptError("a group has no " + inQuotes(name));
        }
    }
    for (lua_Integer i = 1; entries < last && i <= last; ++i) {
        const bool missing = lua_rawgeti(L, table, i) == LUA_TNIL;
        lua_pop(L, 1);
        if (missing) {
            throw ScriptError("the list of a group has a hole: item " + std::to_string(i) + " is nil");
        }
    }
}

void readGroup(Reading& r, int table) {
    lua_State* L = r.L;
    if (!r.namesChecked.contains(lua_topointer(L, table))) {
        checkGroupNames(L, table);
        r.namesChecked.insert(lua_topointer(L, table));
    }
    const size_t count = lua_rawlen(L, table);
    if (r.depth >= Drawing::MAX_GROUP_DEPTH) {
        throw ScriptError("groups go at most 8 deep");
    }

    auto place = r.place ? std::make_shared<DrawingPlace>(*r.place) : std::make_shared<DrawingPlace>();
    const double x = optionalNumber(L, table, "x", 0);
    const double y = optionalNumber(L, table, "y", 0);
    const double scale = optionalNumber(L, table, "scale", 1);
    const double angle = optionalNumber(L, table, "angle", 0);
    if (scale < 0 || scale > Drawing::MAX_SCALE) {
        throw ScriptError("\"scale\" is a number from 0 to 1000000");
    }
    cairo_matrix_translate(&place->matrix, x, y);
    cairo_matrix_rotate(&place->matrix, std::fmod(angle, 360) * std::numbers::pi / 180);
    cairo_matrix_scale(&place->matrix, scale, scale);
    const auto& m = place->matrix;
    const double total = std::sqrt(std::abs(m.xx * m.yy - m.xy * m.yx));
    if (total > Drawing::MAX_SCALE) {
        throw ScriptError("the groups scale by more than 1000000 together");
    }
    if (field(L, table, "clip")) {
        const int clip = lua_gettop(L);
        if (!lua_istable(L, clip)) {
            throw ScriptError("\"clip\" is a box such as { x = 0, y = 0, width = 10, height = 10 }");
        }
        named(inQuotes("clip"), [&] {
            for (const char* name: {"x", "y", "width", "height"}) {
                const bool found = field(L, clip, name);
                lua_pop(L, 1);
                if (!found) {
                    throw ScriptError("a box needs x, y, width and height");
                }
            }
            checkFields(L, clip, {"x", "y", "width", "height"}, "a box has no");
            const xoj::util::Rectangle<double> box{optionalNumber(L, clip, "x", 0), optionalNumber(L, clip, "y", 0),
                                                   optionalNumber(L, clip, "width", 0),
                                                   optionalNumber(L, clip, "height", 0)};
            if (box.width < 0 || box.height < 0) {
                throw ScriptError("the width and height of a box are not negative");
            }
            place->clips.push_back({place->matrix, box});
            return 0;
        });
    }
    lua_pop(L, 1);

    // Scaled to nothing: there is no matrix for Cairo, but its items are read and checked like all others
    place->hidden = place->hidden || total < Drawing::MIN_SCALE;
    const std::string groupId = optionalId(L, table);
    const auto outer = std::move(r.place);
    const std::string outerId = r.id;
    r.place = std::move(place);
    if (!groupId.empty()) {
        r.id = groupId;
    }
    ++r.depth;
    readItems(r, table, count);
    --r.depth;
    r.place = outer;
    r.id = outerId;
}

/// The kinds which only a drawing knows, or reads on its own. Every other one is an element
struct ItemKind {
    std::string_view name;
    void (*read)(Reading& r, int table);
};
constexpr ItemKind ITEM_KINDS[] = {{"path", readPath}, {"group", readGroup}, {"text", readWords}};

void readItems(Reading& r, int list, size_t count) {
    lua_State* L = r.L;
    // For all which one level of groups has on the stack
    if (!lua_checkstack(L, 32)) {
        throw ScriptError("there is no memory for the groups");
    }
    const std::string outer = r.name;
    for (size_t i = 1; i <= count; ++i) {
        std::string where = "item " + std::to_string(i);
        try {
            if (++r.count > r.rules.limits.items) {
                throw ScriptError("a drawing has at most " + std::to_string(r.rules.limits.items) +
                                  " items, those of its groups included");
            }
            if (lua_rawgeti(L, list, static_cast<lua_Integer>(i)) != LUA_TTABLE) {
                throw ScriptError("an item is a table with a \"kind\"");
            }
            const int table = lua_gettop(L);
            if (!field(L, table, "kind") || lua_type(L, -1) != LUA_TSTRING) {
                throw ScriptError("an item needs a \"kind\", such as \"path\"");
            }
            const std::string_view asked = bytesAt(L, -1);
            // No kind of an item is long or has a zero byte, and a message must not be either
            if (asked.size() > 40 || !g_utf8_validate(asked.data(), static_cast<gssize>(asked.size()), nullptr)) {
                throw ScriptError("there is no item of the kind " + inQuotes(asked));
            }
            const std::string kind(asked);
            lua_pop(L, 1);
            where += " (" + kind + ")";
            r.name = outer.empty() ? where : outer + ": " + where;
            const auto* own = std::find_if(std::begin(ITEM_KINDS), std::end(ITEM_KINDS),
                                           [&](const ItemKind& k) { return k.name == kind; });
            (own != std::end(ITEM_KINDS) ? own->read : readElement)(r, table);
            lua_settop(L, table - 1);
        } catch (const ScriptError& e) {
            throw ScriptError(where + ": " + e.what());
        }
    }
    r.name = outer;
}

}  // namespace

std::optional<std::shared_ptr<const Drawing>> readPreview(lua_State* L, int index, const ItemRules& rules) {
    if (lua_isnil(L, index)) {
        return std::nullopt;
    }
    if (lua_isboolean(L, index) && !lua_toboolean(L, index)) {
        return std::shared_ptr<const Drawing>();
    }
    if (!lua_istable(L, index)) {
        throw ScriptError("the " + std::string(rules.place) + " is a list of items, nil or false");
    }
    const size_t count = lua_rawlen(L, index);
    if (count == 0) {
        lua_pushnil(L);
        if (lua_next(L, index) != 0) {
            throw ScriptError("the " + std::string(rules.place) +
                              " is a list of items: put an item into braces, as in { item }");
        }
        return std::shared_ptr<const Drawing>();
    }
    if (count > rules.limits.items) {
        throw ScriptError("a drawing has at most " + std::to_string(rules.limits.items) + " items");
    }
    Reading reading{L, rules};
    readItems(reading, lua_absindex(L, index), count);
    Drawing::Problem problem;
    auto drawing = Drawing::make(std::move(reading.items), problem, rules.limits);
    if (!drawing) {
        throw ScriptError(problem.item ? reading.names[*problem.item] + ": " + problem.what : problem.what);
    }
    return drawing;
}

}  // namespace xoj::plugin

#endif
