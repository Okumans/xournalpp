/*
 * Xournal++
 *
 * Lua API, application library: the function tables
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

extern "C" {
#include <lauxlib.h>  // for luaL_Reg
}

/// The functions of `app`: one table for each file. Each ends with {nullptr, nullptr}
namespace xoj::plugin::api {
extern const luaL_Reg actionsFunctions[];
extern const luaL_Reg dialogsFunctions[];
extern const luaL_Reg elementsFunctions[];
extern const luaL_Reg filesFunctions[];
extern const luaL_Reg fontsFunctions[];
extern const luaL_Reg pagesFunctions[];
extern const luaL_Reg uiFunctions[];
extern const luaL_Reg viewFunctions[];

/// The module xoj.plugin
extern const luaL_Reg pluginFunctions[];
/// The module xoj.commands
extern const luaL_Reg commandsFunctions[];
/// What can be called on a command, and the name of its metatable
extern const luaL_Reg commandMethods[];
constexpr const char* COMMAND_METATABLE = "xoj.Command";
}  // namespace xoj::plugin::api
