/*
 * Xournal++
 *
 * Lua API, module xoj: the plugin itself
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstring>  // for strlen
#include <fstream>  // for ifstream
#include <iterator>
#include <string>

#include "plugin/Plugin.h"             // for Plugin, PluginRequest
#include "plugin/PluginPermissions.h"  // for Permission, PathCheck, resolveInsidePluginFolder
#include "util/PathUtil.h"             // for fromGFilename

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

/**
 * Returns a table of the permissions this plugin has: each of `files`, `processes`, `edit` and `everything` is true or
 * false. A plugin without `permissions=` in its plugin.ini has all of them.
 *
 * @return {files:boolean, processes:boolean, edit:boolean, everything:boolean}
 *
 * Example: if xoj.plugin.permissions().files then ... end
 */
static int applib_pluginPermissions(lua_State* L) {
    const auto& perms = Plugin::getPluginFromLua(L)->getPermissions();
    lua_newtable(L);
    for (const auto& info: xoj::plugin::permissionTable()) {
        lua_pushboolean(L, perms.has(info.permission));
        lua_setfield(L, -2, info.name);
    }
    return 1;
}

/**
 * Reads a data file from inside the plugin's own folder as a string of bytes. Works without the `files` permission.
 * Paths that leave the plugin's folder (with `..`, an absolute path outside it or a symbolic link) raise an error.
 *
 * @param path string path relative to the plugin's folder
 * @return string|nil contents of the file, or nil and an error message if it does not exist or cannot be read
 * @return string|nil
 *
 * Example: local data, err = xoj.plugin.readFile("data/presets.json")
 */
static int applib_pluginReadFile(lua_State* L) {
    size_t len = 0;
    const char* rawPath = luaL_checklstring(L, 1, &len);
    if (std::strlen(rawPath) != len) {
        return luaL_error(L, "xoj.plugin.readFile(): path contains a zero byte");
    }

    Plugin* plugin = Plugin::getPluginFromLua(L);
    bool outside = false;
    bool ok = false;
    {  // Destroy C++ objects before luaL_error
        xoj::plugin::PathCheck check = xoj::plugin::PathCheck::MISSING;
        auto resolved =
                xoj::plugin::resolveInsidePluginFolder(plugin->getPath(), Util::fromGFilename(rawPath), &check, true);
        if (resolved) {
            std::ifstream in(*resolved, std::ios::binary);
            if (in) {
                const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (!in.bad()) {
                    lua_pushlstring(L, content.data(), content.size());
                    ok = true;
                }
            }
            if (!ok) {
                lua_pushnil(L);
                lua_pushfstring(L, "cannot read %s", rawPath);
            }
        } else if (check == xoj::plugin::PathCheck::OUTSIDE) {
            outside = true;
        } else {
            lua_pushnil(L);
            lua_pushfstring(L, "cannot open %s: No such file or directory", rawPath);
        }
    }
    if (outside) {
        xoj::plugin::raisePermissionError(L, xoj::plugin::Permission::FILES,
                                          "xoj.plugin.readFile() outside the plugin's folder");
    }
    return ok ? 1 : 2;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::pluginFunctions[] = {{"reload", applib_pluginReload},
                                                                      {"disable", applib_pluginDisable},
                                                                      {"permissions", applib_pluginPermissions, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
                                                                      {"readFile", applib_pluginReadFile, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
                                                                      {nullptr, nullptr}};

#endif
