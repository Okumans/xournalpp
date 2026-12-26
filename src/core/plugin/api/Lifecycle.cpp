/*
 * Xournal++
 *
 * Lua API, module xoj: the plugin itself
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include "plugin/Plugin.h"  // for Plugin, PluginRequest

#include "Common.h"
#include "Tables.h"

/**
 * Loads the plugin again, with what its folder has now. This happens once the call which asks for it has returned;
 * its timers and programs end at once.
 * A plugin which was reloaded in this way cannot ask for it again while it is loaded or from initUi().
 *
 * Example: xoj.plugin.reload()
 */
static int applib_pluginReload(lua_State* L) {
    Plugin::getPluginFromLua(L)->request(PluginRequest::RELOAD);
    return 0;
}

/**
 * Switches the plugin off, as the plugin manager does: it stays off until the user switches it on there. This happens
 * once the call which asks for it has returned; its timers and programs end at once.
 *
 * Example: xoj.plugin.disable()
 */
static int applib_pluginDisable(lua_State* L) {
    Plugin::getPluginFromLua(L)->request(PluginRequest::SWITCH_OFF);
    return 0;
}

const luaL_Reg xoj::plugin::api::pluginFunctions[] = {
        {"reload", applib_pluginReload}, {"disable", applib_pluginDisable}, {nullptr, nullptr}};

#endif
