/*
 * Xournal++
 *
 * Lua API, application library: what all its files share
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>         // for isfinite
#include <exception>     // for exception
#include <shared_mutex>  // for shared_lock
#include <stdexcept>     // for runtime_error
#include <string>        // for string

#include "control/Control.h"           // for Control
#include "model/Document.h"            // for Document
#include "plugin/Plugin.h"             // for Plugin
#include "plugin/PluginPermissions.h"  // for Permission, requirePermission
#include "plugin/ScriptDocument.h"     // for ScriptDocument

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_error
#include <lua.h>      // for lua_State, lua_CFunction
}

namespace xoj::plugin {
/// Becomes a Lua error with the place in the script. A C++ function can throw it with objects alive
class ScriptError: public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
/// The document cannot be changed now. A Lua error, which xoj.document.edit() turns into `nil, reason`
class EditRefused: public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// A check asks about a value and changes nothing: what it changed would be checked again, without an end
inline void refuseInCheck(lua_State* L, const char* name) {
    if (Plugin::getPluginFromLua(L)->isChecking()) {
        throw ScriptError(std::string(name) + " cannot be called from the \"check\" of a field");
    }
}
}  // namespace xoj::plugin

/**
 * Every C function which Lua runs for the library is called through this: checks the registered permission in one
 * place, and whether it can be called inside of an edit, and catches C++ exceptions so none crosses the C frames of
 * Lua. A Lua error raised inside the function is a longjmp and skips destructors: the functions check their arguments
 * before they make objects.
 */
inline int applib_guarded(lua_State* L) {
    const lua_CFunction function = lua_tocfunction(L, lua_upvalueindex(1));
    const auto required = static_cast<xoj::plugin::Permission>(lua_tointeger(L, lua_upvalueindex(2)));
    if (required != xoj::plugin::Permission::NONE) {
        const char* what = lua_tostring(L, lua_upvalueindex(3));
        xoj::plugin::requirePermission(L, required, what ? what : "this function");
    }
    // ApiReg::InDraw, before the others: it says more
    if (lua_tointeger(L, lua_upvalueindex(5)) == 0 && Plugin::getPluginFromLua(L)->isDrawing()) {
        return luaL_error(L, "%s cannot be used while a drawing is drawn", lua_tostring(L, lua_upvalueindex(3)));
    }
    // ApiReg::InEdit
    if (const auto when = lua_tointeger(L, lua_upvalueindex(4)); when != 1) {
        const auto* document = xoj::plugin::ScriptDocument::of(L);
        if (when == 0 && document && document->getEdit()) {
            return luaL_error(L, "%s cannot be called inside of xoj.document.edit()",
                              lua_tostring(L, lua_upvalueindex(3)));
        }
        if (Plugin::getPluginFromLua(L)->isReadOnly()) {
            return luaL_error(L,
                              "%s cannot be called from press, move and cancel of a tool, for which the document is "
                              "changed in release, or from check of a field: they only read",
                              lua_tostring(L, lua_upvalueindex(3)));
        }
    }
    try {
        return function(L);
    } catch (const xoj::plugin::ScriptError& e) {
        luaL_where(L, 1);
        lua_pushstring(L, e.what());
        lua_concat(L, 2);
    } catch (const std::exception& e) {
        lua_pushstring(L, e.what());
    }
    return lua_error(L);  // Outside the handler: it does not return
}

inline void pushGuarded(lua_State* L, lua_CFunction function,
                        xoj::plugin::Permission permission = xoj::plugin::Permission::NONE,
                        const char* qualifiedName = nullptr, int inEdit = 1, int inDraw = 1) {
    lua_pushcfunction(L, function);
    lua_pushinteger(L, static_cast<lua_Integer>(permission));
    lua_pushstring(L, qualifiedName ? qualifiedName : "this function");
    lua_pushinteger(L, inEdit);
    lua_pushinteger(L, inDraw);
    lua_pushcclosure(L, applib_guarded, 5);
}

inline int luaLErrorAfterUnlock(lua_State* L, std::shared_lock<Document>& lock, const std::string& message) {
    // Lua errors may use longjmp and bypass destructors unless Lua is compiled as C++:
    // https://www.lua.org/manual/5.4/manual.html#4.4
    // https://www.lua.org/pil/24.3.2.html
    // http://lua-users.org/wiki/ErrorHandlingBetweenLuaAndCplusplus
    lock.unlock();
    return luaL_error(L, "%s", message.c_str());
}

/**
 * The Control, for the functions which need the window, its actions or a document. There is none while the plugin is
 * loaded and while initUi() runs: calling such a function then is a Lua error.
 */
inline Control* controlWithWindow(lua_State* L) {
    Control* control = Plugin::getPluginFromLua(L)->getControl();
    if (!control->getWindow()) {
        luaL_error(L, "this function needs the application window: it cannot be called while the plugin is loaded or "
                      "from initUi()");
    }
    return control;
}

/*
 * Code conventions:
 *     Error handling:
 *         luapi functions should call `return luaL_error(L, fmt, ...)` if
 *         something *unexpected happens* (e.g. wrong arguments). This throws a
 *         real lua error.
 *         They may also `return nil, errorMessage`. This behavior is reserved for
 *         things that are *expected to happen* (e.g. ressource is not
 *         available).
 */

/**
 * The number at idx, as a coordinate or a size. Not a number, infinity and values far beyond any page are Lua errors:
 * they would be saved into the file, and dividing a spline with them does not end.
 */
inline double checkFinite(lua_State* L, int idx, const char* what) {
    constexpr double LIMIT = 1e9;
    const double value = lua_tonumber(L, idx);
    if (!lua_isnumber(L, idx) || !std::isfinite(value) || std::abs(value) > LIMIT) {
        luaL_error(L, "%s must be a finite number", what);
    }
    return value;
}

inline double checkPositive(lua_State* L, int idx, const char* what) {
    const double value = checkFinite(L, idx, what);
    if (value <= 0) {
        luaL_error(L, "%s must be positive", what);
    }
    return value;
}
