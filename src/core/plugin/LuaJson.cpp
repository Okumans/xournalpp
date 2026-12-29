#include "LuaJson.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, sort
#include <cmath>      // for isfinite
#include <cstdint>    // for int64_t
#include <utility>    // for move, pair
#include <vector>     // for vector

extern "C" {
#include <lauxlib.h>  // for luaL_typename
}

namespace xoj::plugin {
namespace json = xoj::json;

namespace {

/**
 * Turns a value of a script into JSON. Raises no Lua error and runs no code of the script: tables are read without
 * their metatables. Stops at the first thing which cannot be stored.
 */
class Converter {
public:
    Converter(lua_State* L, size_t maxBytes): L(L), maxBytes(maxBytes), budget(maxBytes) {}

    bool convert(int index, json::Value& out, size_t depth = 0) {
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
                    return fail("NaN and infinity cannot be stored");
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
            default:
                return fail(std::string("a ") + luaL_typename(L, index) + " cannot be stored");
        }
    }

    std::string problem;

private:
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
        if (depth > json::MAX_DEPTH) {
            return fail("tables are nested more than " + std::to_string(json::MAX_DEPTH) + " deep");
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

        if (!numbered.empty() && !named.empty()) {
            return fail("a table has both numbers and texts as keys");
        }
        if (!numbered.empty()) {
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
    std::vector<const void*> path;  ///< The tables which are being read
    size_t maxBytes;
    size_t budget;
};

}  // namespace

std::optional<json::Value> toJsonValue(lua_State* L, int index, size_t maxBytes, std::string& problem) {
    json::Value value;
    Converter converter(L, maxBytes);
    if (!converter.convert(index, value)) {
        problem = std::move(converter.problem);
        return std::nullopt;
    }
    return value;
}

std::optional<std::string> toJson(lua_State* L, int index, size_t maxBytes, std::string& problem) {
    const auto value = toJsonValue(L, index, maxBytes, problem);
    if (!value) {
        return std::nullopt;
    }
    auto text = json::write(*value);
    if (!text) {
        problem = "it cannot be written";
    }
    return text;
}

void pushJson(lua_State* L, const json::Value& value) {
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
            pushJson(L, element);
            lua_rawseti(L, -2, ++n);
        }
    } else if (const auto* object = std::get_if<json::Object>(&value.data)) {
        lua_newtable(L);
        for (const json::Member& member: *object) {
            lua_pushlstring(L, member.name.data(), member.name.size());
            pushJson(L, member.value);
            lua_rawset(L, -3);
        }
    } else {
        lua_pushnil(L);
    }
}

}  // namespace xoj::plugin

#endif
