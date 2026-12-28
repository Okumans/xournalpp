/*
 * Xournal++
 *
 * Lua API: the fields of a table of options, which is the first argument
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "control/commands/CanvasShortcut.h"  // for parseShortcut

extern "C" {
#include <lauxlib.h>  // for luaL_error
#include <lua.h>      // for lua_State
}

// Each raises a Lua error, which skips destructors: call them before there are objects

namespace xoj::plugin::api {

/// Leaves the field on the stack, so that the text stays valid. nullptr if there is none
inline const char* stringField(lua_State* L, const char* key) {
    const int type = lua_getfield(L, 1, key);
    if (type != LUA_TNIL && type != LUA_TSTRING) {
        luaL_error(L, "\"%s\" must be a string", key);
    }
    return lua_tostring(L, -1);
}

/// @param thing what needs it, such as "A command"
inline const char* requiredStringField(lua_State* L, const char* key, const char* thing) {
    const char* text = stringField(L, key);
    if (!text || !*text) {
        luaL_error(L, "%s needs \"%s\"", thing, key);
    }
    return text;
}

/// A key as it is written for a shortcut
inline const char* keyField(lua_State* L, const char* key) {
    const char* text = stringField(L, key);
    if (text && !xoj::commands::parseShortcut(text)) {
        luaL_error(L, "\"%s\" is not a key: \"%s\"", key, text);
    }
    return text;
}

inline bool booleanField(lua_State* L, const char* key, bool fallback) {
    const int type = lua_getfield(L, 1, key);
    if (type != LUA_TNIL && type != LUA_TBOOLEAN) {
        luaL_error(L, "\"%s\" must be true or false", key);
    }
    const bool value = type == LUA_TNIL ? fallback : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return value;
}

/// Letters, digits, "-", "_" and "."
inline void checkOwnId(lua_State* L, const char* id) {
    for (const char* c = id; *c; ++c) {
        if (!g_ascii_isalnum(*c) && *c != '-' && *c != '_' && *c != '.') {
            luaL_error(L, "The id \"%s\" has other characters than letters, digits, \"-\", \"_\" and \".\"", id);
        }
    }
}

}  // namespace xoj::plugin::api
