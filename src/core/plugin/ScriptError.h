/*
 * Xournal++
 *
 * Errors between C++ and a plugin's script
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <exception>  // for exception
#include <stdexcept>  // for runtime_error
#include <string>     // for string

extern "C" {
#include <lauxlib.h>  // for luaL_where, luaL_tolstring
#include <lua.h>      // for lua_State
}

namespace xoj::plugin {
/// Becomes a Lua error with the place in the script. A C++ function can throw it with objects alive
class ScriptError: public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/**
 * Calls `fn` for a C function which Lua runs, and makes a Lua error of a C++ exception: none may cross the C frames of
 * Lua. `fn` must have no destructor, because a Lua error is a longjmp.
 */
template <class Fn>
int callGuarded(lua_State* L, Fn fn) {
    try {
        return fn();
    } catch (const ScriptError& e) {
        luaL_where(L, 1);
        lua_pushstring(L, e.what());
        lua_concat(L, 2);
    } catch (const std::exception& e) {
        lua_pushstring(L, e.what());
    }
    return lua_error(L);  // Outside the handler: it does not return
}

/**
 * The text of the error value on top of the stack. A script may raise any value, for example a table, for which
 * lua_tostring() returns NULL.
 */
inline std::string errorMessage(lua_State* L) {
    // As tostring() does: also for values with a __tostring metamethod
    lua_pushcfunction(L, [](lua_State* state) {
        luaL_tolstring(state, 1, nullptr);
        return 1;
    });
    lua_pushvalue(L, -2);
    // Protected: a __tostring metamethod may raise an error itself
    const bool converted = lua_pcall(L, 1, 1, 0) == LUA_OK;
    const char* text = converted ? lua_tostring(L, -1) : nullptr;
    std::string message = text ? text : "(the error value cannot be shown)";
    lua_pop(L, 1);
    return message;
}
}  // namespace xoj::plugin

#endif
