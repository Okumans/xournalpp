/*
 * Xournal++
 *
 * Lua API, module xoj.json: JSON for what a plugin says to others and hears from them
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>  // for size_t
#include <string>   // for string, to_string

#include "plugin/LuaJson.h"  // for toJson, pushJson, markJsonList
#include "util/Json.h"       // for parse

#include "Common.h"
#include "Tables.h"

namespace {

/// Of a text which is written or read
constexpr size_t MAX_BYTES = 32 * 1024 * 1024;

int failWith(lua_State* L, const std::string& problem) {
    lua_pushnil(L);
    lua_pushlstring(L, problem.data(), problem.size());
    return 2;
}

}  // namespace

/**
 * The value as JSON, without line breaks: so one message is one line.
 *
 * Possible are texts of valid UTF-8, finite numbers, true, false, xoj.json.NULL and tables of these. A table with the
 * keys 1 to n is a list, one with texts as keys an object. An empty table is an object, {}; mark it with
 * xoj.json.list() to write []. Metatables are not asked. A whole number stays one; a float is written with a fraction
 * (7 / 1 gives 7.0). The members of an object come in the order of their names. A member which is nil is not there:
 * to write "id":null, set it to xoj.json.NULL.
 *
 * An error for anything else: a function, a text which is no UTF-8, NaN or infinity, a list with gaps, a table which
 * contains itself, more than 128 levels, more than 32 MiB, more than 1,000,000 values. What it writes, decode() reads.
 *
 * @param value any
 * @return string
 *
 * Example: process:write(xoj.json.encode{ type = "question", text = "Why?" } .. "\n")
 */
static int applib_jsonEncode(lua_State* L) {
    luaL_checkany(L, 1);
    lua_settop(L, 1);
    bool failed = false;
    {
        std::string problem;
        auto text = xoj::plugin::toJson(L, 1, MAX_BYTES, problem, xoj::plugin::JsonMarks::YES);
        lua_settop(L, 1);
        if (text && text->size() > MAX_BYTES) {  // Escapes make it longer than what was counted
            problem = "it is larger than " + std::to_string(MAX_BYTES / 1024) + " KB";
            text.reset();
        }
        if (text) {
            lua_pushlstring(L, text->data(), text->size());
        } else {
            failed = true;
            lua_pushfstring(L, "xoj.json.encode: %s", problem.c_str());
        }
    }
    return failed ? lua_error(L) : 1;
}

/**
 * The value of a JSON text. Never an error for what is wrong with the text, as it comes from others: nil and what is
 * wrong, with the place (the bytes are counted from 1).
 *
 * An object gives a table, a list a table which xoj.json.list() has marked. null in an object is not there (so
 * {"result":null} looks like {}); null in a list, or by itself, is xoj.json.NULL, which counts as true in an `if`:
 * compare with it. Half of a surrogate pair, which JavaScript writes when it cuts a text, becomes U+FFFD. A number
 * without fraction and exponent which fits into 64 bits is an integer, any other one a float, which keeps about 17
 * digits. Refused are what JSON does not allow (also NaN and Infinity), text which is no UTF-8 (also one which begins
 * with a byte order mark), two members of the same name, a number too large for a float, more than 128 levels, more
 * than 32 MiB and more than 1,000,000 values.
 *
 * @param text string
 * @return any value, string|nil problem
 *
 * Example:
 * local message, problem = xoj.json.decode(line)
 * if message == nil then xoj.toast(problem) end
 */
static int applib_jsonDecode(lua_State* L) {
    size_t length = 0;
    const char* text = luaL_checklstring(L, 1, &length);
    if (length > MAX_BYTES) {
        return failWith(L, "the text is larger than " + std::to_string(MAX_BYTES / 1024) + " KB");
    }
    luaL_checkstack(L, xoj::plugin::MARKED_JSON_STACK, nullptr);
    std::string problem;
    const auto value = xoj::json::parse(
            {text, length}, &problem,
            {xoj::plugin::MAX_JSON_VALUES, xoj::plugin::MAX_JSON_DEPTH, xoj::json::HalfPairs::REPLACE});
    if (!value) {
        return failWith(L, problem);
    }
    xoj::plugin::pushJson(L, *value, xoj::plugin::JsonMarks::YES);
    return 1;
}

/**
 * Marks the table as a list and gives it back: so an empty one is written as [] and not as {}. A table with another
 * metatable is an error.
 *
 * @param list table|nil a new one if none is given
 * @return table
 *
 * Example: xoj.json.encode{ tools = xoj.json.list{} }  -- {"tools":[]}
 */
static int applib_jsonList(lua_State* L) {
    lua_settop(L, 1);
    if (lua_isnil(L, 1)) {
        lua_newtable(L);
        lua_replace(L, 1);
    }
    luaL_checktype(L, 1, LUA_TTABLE);
    if (!xoj::plugin::markJsonList(L, 1)) {
        return luaL_error(L, "xoj.json.list: the table has a metatable of its own");
    }
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::jsonFunctions[] = {
        {"encode", applib_jsonEncode, Permission::NONE, ApiReg::InEdit::YES, IN_DRAW},
        {"decode", applib_jsonDecode, Permission::NONE, ApiReg::InEdit::YES, IN_DRAW},
        {"list", applib_jsonList, Permission::NONE, ApiReg::InEdit::YES, IN_DRAW},
        {nullptr, nullptr}};

#endif
