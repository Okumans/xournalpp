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

/// One table for each file of this folder. Each ends with {nullptr, nullptr}
namespace xoj::plugin::api {
extern const luaL_Reg actionsFunctions[];
extern const luaL_Reg dialogsFunctions[];
extern const luaL_Reg elementsFunctions[];
extern const luaL_Reg filesFunctions[];
extern const luaL_Reg fontsFunctions[];
extern const luaL_Reg pagesFunctions[];
extern const luaL_Reg uiFunctions[];
extern const luaL_Reg viewFunctions[];
}  // namespace xoj::plugin::api
