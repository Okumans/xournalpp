/*
 * Xournal++
 *
 * Lua API, application library
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

extern "C" {
#include <lua.h>  // for lua_State
}

/// Opens the application library, `app`
int luaopen_app(lua_State* L);
