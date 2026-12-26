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

namespace xoj::plugin {
/**
 * The newest version of the plugin interface. `app` is version 1, which plugin.ini files without "api=" ask for;
 * `xoj` came with version 2. Within one version there are only additions.
 */
constexpr int API_VERSION = 2;
}  // namespace xoj::plugin

/// Opens the application library, `app`
int luaopen_app(lua_State* L);

/// Opens the library `xoj`
int luaopen_xoj(lua_State* L);
