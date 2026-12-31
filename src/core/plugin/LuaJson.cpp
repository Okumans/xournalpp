#include "LuaJson.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, sort
#include <cmath>      // for isfinite
#include <cstdint>    // for int64_t
#include <utility>    // for move, pair
#include <vector>     // for vector

extern "C" {
#include <lauxlib.h>  // for luaL_typename, luaL_newmetatable
}

namespace xoj::plugin {
namespace json = xoj::json;

namespace {

constexpr const char* LIST_METATABLE = "xoj.JsonList";
/// Its address is xoj.json.NULL
const char NULL_MARK = 0;

void pushNull(lua_State* L) { lua_pushlightuserdata(L, const_cast<char*>(&NULL_MARK)); }

/// Whether the table at `index` has the mark. Runs no code of the script
bool isMarkedList(lua_State* L, int index) {
    if (!lua_getmetatable(L, index)) {
        return false;
    }
    luaL_getmetatable(L, LIST_METATABLE);
    const bool marked = lua_rawequal(L, -1, -2);
    lua_pop(L, 2);
    return marked;
}

/**
 * Turns a value of a script into JSON. Raises no Lua error and runs no code of the script: tables are read without
 * their metatables. Stops at the first thing which cannot be stored.
 */
class Converter {
public:
    Converter(lua_State* L, size_t maxBytes, JsonMarks marks):
            L(L), marks(marks == JsonMarks::YES), maxBytes(maxBytes), budget(maxBytes) {}

    bool convert(int index, json::Value& out, size_t depth = 0) {
        if (marks && valuesLeft-- == 0) {
            return fail("it has more than " + std::to_string(MAX_JSON_VALUES) + " values");
        }
        switch (lua_type(L, index)) {
            case LUA_TBOOLEAN:
                out.data = lua_toboolean(L, index) != 0;
                return spend(1);
            case LUA_TNUMBER:
                if (lua_isinteger(L, index)) {
                    out.data = static_cast<int64_t>(lua_tointeger(L, index));
                } else if (const double d = lua_tonumber(L, index); std::isfinite(d)) {
                    out.data = d;
                } else {
                    return fail(std::string("NaN and infinity cannot be ") + verb());
                }
                return spend(1);
            case LUA_TSTRING: {
                std::string text;
                if (!string(index, text)) {
                    return false;
                }
                out.data = std::move(text);
                return true;
            }
            case LUA_TTABLE:
                return table(index, out, depth + 1);
            case LUA_TLIGHTUSERDATA:
                if (marks && lua_touserdata(L, index) == &NULL_MARK) {
                    out.data = nullptr;
                    return spend(1);
                }
                [[fallthrough]];
            default:
                return fail(std::string("a ") + luaL_typename(L, index) + " cannot be " + verb());
        }
    }

    std::string problem;

private:
    const char* verb() const { return marks ? "written as JSON" : "stored"; }

    bool fail(std::string what) {
        problem = std::move(what);
        return false;
    }

    /// Each value takes at least a byte: so a table which holds the same tables many times ends soon
    bool spend(size_t bytes) {
        if (bytes > budget) {
            return fail("it is larger than " + std::to_string(maxBytes / 1024) + " KB");
        }
        budget -= bytes;
        return true;
    }

    bool string(int index, std::string& out) {
        size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        if (!spend(1 + length)) {
            return false;
        }
        out.assign(text, length);
        return json::isUtf8(out) || fail("a text is not valid UTF-8");
    }

    bool table(int index, json::Value& out, size_t depth) {
        const size_t maxDepth = marks ? MAX_JSON_DEPTH : json::MAX_DEPTH;
        if (depth > maxDepth) {
            return fail("tables are nested more than " + std::to_string(maxDepth) + " deep");
        }
        const void* self = lua_topointer(L, index);
        if (std::find(path.begin(), path.end(), self) != path.end()) {
            return fail("a table contains itself");
        }
        if (!spend(1) || !lua_checkstack(L, 4)) {
            return problem.empty() ? fail("there is no memory left") : false;
        }
        path.push_back(self);
        index = lua_absindex(L, index);

        std::vector<std::pair<lua_Integer, json::Value>> numbered;
        json::Object named;
        lua_pushnil(L);
        while (lua_next(L, index) != 0) {
            json::Value value;
            if (!convert(-1, value, depth)) {
                return false;  // What is left on the stack goes away with the error
            }
            if (lua_type(L, -2) == LUA_TSTRING) {
                std::string name;
                if (!string(-2, name)) {
                    return false;
                }
                named.push_back({std::move(name), std::move(value)});
            } else if (lua_isinteger(L, -2)) {
                numbered.emplace_back(lua_tointeger(L, -2), std::move(value));
            } else {
                return fail("the keys of a table must be texts or whole numbers");
            }
            lua_pop(L, 1);
        }
        path.pop_back();

        const bool marked = marks && isMarkedList(L, index);
        if (marked && !named.empty()) {
            return fail("a list of xoj.json.list() has a text as a key");
        }
        if (!numbered.empty() && !named.empty()) {
            return fail("a table has both numbers and texts as keys");
        }
        if (marked || !numbered.empty()) {
            json::Array array(numbered.size());
            for (auto& [key, value]: numbered) {
                // The keys differ: they are 1 to n exactly if all are between these
                if (key < 1 || static_cast<size_t>(key) > array.size()) {
                    return fail("a list has gaps, or a key below 1: its keys must be 1, 2, 3 and so on");
                }
                array[static_cast<size_t>(key) - 1] = std::move(value);
            }
            out.data = std::move(array);
        } else {
            // lua_next() has no fixed order: the same table must give the same text
            std::sort(named.begin(), named.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
            out.data = std::move(named);
        }
        return true;
    }

    lua_State* L;
    bool marks;
    std::vector<const void*> path;  ///< The tables which are being read
    size_t maxBytes;
    size_t budget;
    size_t valuesLeft = MAX_JSON_VALUES;  ///< With marks: no more than xoj.json.decode reads
};

}  // namespace

void openJsonMarks(lua_State* L) {
    luaL_newmetatable(L, LIST_METATABLE);
    lua_pop(L, 1);
    pushNull(L);
}

bool markJsonList(lua_State* L, int index) {
    index = lua_absindex(L, index);
    if (lua_getmetatable(L, index)) {
        lua_pop(L, 1);
        return isMarkedList(L, index);
    }
    luaL_getmetatable(L, LIST_METATABLE);
    lua_setmetatable(L, index);
    return true;
}

std::optional<json::Value> toJsonValue(lua_State* L, int index, size_t maxBytes, std::string& problem,
                                       JsonMarks marks) {
    json::Value value;
    Converter converter(L, maxBytes, marks);
    if (!converter.convert(index, value)) {
        problem = std::move(converter.problem);
        return std::nullopt;
    }
    return value;
}

std::optional<std::string> toJson(lua_State* L, int index, size_t maxBytes, std::string& problem, JsonMarks marks) {
    const auto value = toJsonValue(L, index, maxBytes, problem, marks);
    if (!value) {
        return std::nullopt;
    }
    auto text = json::write(*value, marks == JsonMarks::YES ? MAX_JSON_DEPTH : json::MAX_DEPTH);
    if (!text) {
        problem = "it cannot be written";
    }
    return text;
}

void pushJson(lua_State* L, const json::Value& value, JsonMarks marks) {
    if (const auto* b = std::get_if<bool>(&value.data)) {
        lua_pushboolean(L, *b);
    } else if (const auto* i = std::get_if<int64_t>(&value.data)) {
        lua_pushinteger(L, static_cast<lua_Integer>(*i));
    } else if (const auto* d = std::get_if<double>(&value.data)) {
        lua_pushnumber(L, *d);
    } else if (const auto* s = std::get_if<std::string>(&value.data)) {
        lua_pushlstring(L, s->data(), s->size());
    } else if (const auto* array = std::get_if<json::Array>(&value.data)) {
        lua_newtable(L);
        lua_Integer n = 0;
        for (const json::Value& element: *array) {
            pushJson(L, element, marks);
            lua_rawseti(L, -2, ++n);
        }
        if (marks == JsonMarks::YES) {
            luaL_setmetatable(L, LIST_METATABLE);
        }
    } else if (const auto* object = std::get_if<json::Object>(&value.data)) {
        lua_newtable(L);
        for (const json::Member& member: *object) {
            lua_pushlstring(L, member.name.data(), member.name.size());
            if (std::holds_alternative<std::nullptr_t>(member.value.data)) {
                lua_pushnil(L);  // The key is not there, with marks too
            } else {
                pushJson(L, member.value, marks);
            }
            lua_rawset(L, -3);
        }
    } else if (marks == JsonMarks::YES) {
        pushNull(L);
    } else {
        lua_pushnil(L);
    }
}

}  // namespace xoj::plugin

#endif
