/*
 * Xournal++
 *
 * Lua API, module xoj.settings: values which a plugin keeps between starts
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <optional>   // for optional
#include <string>     // for string

#include <glib.h>  // for g_warning

#include "control/Control.h"            // for Control
#include "control/events/AppEvents.h"   // for AppEvents
#include "control/settings/Settings.h"  // for Settings
#include "plugin/LuaJson.h"             // for toJson, pushJson
#include "plugin/Plugin.h"              // for Plugin
#include "plugin/PluginSettings.h"      // for PluginSettings
#include "util/Json.h"                  // for Value, parse

#include "Common.h"
#include "Tables.h"

namespace {

using xoj::plugin::PluginSettings;
namespace json = xoj::json;

PluginSettings settingsOf(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    return PluginSettings(*plugin->getControl()->getSettings(), plugin->getId());
}

const char* checkName(lua_State* L) {
    size_t length = 0;
    const char* name = luaL_checklstring(L, 1, &length);
    if (!PluginSettings::isName({name, length})) {
        luaL_error(L, "A name of a setting is a text of 1 to %d bytes of valid text",
                   static_cast<int>(PluginSettings::MAX_NAME_BYTES));
    }
    return name;
}

void noteChange(lua_State* L, const char* name) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    plugin->getControl()->getEvents().noteSetting(plugin->getId(), name);
}

}  // namespace

/**
 * Reads a setting of this plugin, see xoj.settings.set. Each call gives a new table.
 *
 * @param name string
 * @return any the value, or nil if there is none. If the stored text is broken, nil and what is wrong with it; it stays
 * as it is until the plugin sets or removes the setting.
 *
 * Example: local width = xoj.settings.get("width") or 100
 */
static int applib_settingsGet(lua_State* L) {
    lua_settop(L, 1);
    const char* name = checkName(L);
    // Before there are objects: this may raise a Lua error
    luaL_checkstack(L, xoj::plugin::JSON_STACK, "too deeply nested");

    const std::optional<std::string> text = settingsOf(L).get(name);
    if (!text) {
        lua_pushnil(L);
        return 1;
    }
    std::string error;
    const std::optional<json::Value> value = json::parse(*text, &error);
    if (!value) {
        g_warning("Plugin \"%s\": the stored setting \"%s\" is broken: %s",
                  Plugin::getPluginFromLua(L)->getId().c_str(), name, error.c_str());
        lua_pushnil(L);
        lua_pushfstring(L, "the stored setting \"%s\" is broken: %s", name, error.c_str());
        return 2;
    }
    xoj::plugin::pushJson(L, *value);
    return 1;
}

/**
 * Keeps a value under a name, also after Xournal++ is closed. Only this plugin sees it: it is found again by the id of
 * the plugin ("id=" in plugin.ini, else the name of its folder), also after it was switched off or not installed.
 *
 * A value is a text of valid UTF-8, a number (whole numbers stay whole numbers), true or false, or a table of these:
 * either a list (keys 1, 2, 3 and so on without gaps) or a table with texts as keys, nested at most 32 deep. Metatables
 * are not kept, and an empty table is read back as an empty table. Not stored: nil (see xoj.settings.remove),
 * functions, userdata, tables which contain themselves, NaN and infinity. A value may take up to 64 KB, as JSON text,
 * and all settings of a plugin 1 MB; larger data belongs into a file, see app.getFolder().
 *
 * @param name string 1 to 128 bytes of valid text
 * @param value any
 *
 * Example: xoj.settings.set("recent", { "a.pdf", "b.pdf" })
 */
static int applib_settingsSet(lua_State* L) {
    lua_settop(L, 2);
    const char* name = checkName(L);
    luaL_argcheck(L, !lua_isnil(L, 2), 2, "nil cannot be stored: use xoj.settings.remove(name)");
    bool changed = false;
    bool failed = false;
    {  // lua_error() skips destructors
        std::string problem;
        if (const auto text = xoj::plugin::toJson(L, 2, PluginSettings::MAX_VALUE_BYTES, problem)) {
            switch (settingsOf(L).set(name, *text)) {
                case PluginSettings::Result::CHANGED:
                    changed = true;
                    break;
                case PluginSettings::Result::UNCHANGED:
                    break;
                case PluginSettings::Result::TOO_LARGE:
                    problem = "all settings of a plugin together may take 1 MB, and one value 64 KB";
                    break;
                case PluginSettings::Result::BAD_PLUGIN_ID:
                    problem = "the name of the folder of the plugin is not valid text: add \"id=\" to its plugin.ini";
                    break;
            }
        }
        if (!problem.empty()) {
            luaL_where(L, 1);
            lua_pushfstring(L, "The setting \"%s\" cannot be stored: %s", name, problem.c_str());
            lua_concat(L, 2);
            failed = true;
        }
    }
    if (failed) {
        return lua_error(L);
    }
    if (changed) {
        noteChange(L, name);
    }
    return 0;
}

/**
 * Forgets a setting.
 *
 * @param name string
 * @return boolean whether there was one
 *
 * Example: xoj.settings.remove("recent")
 */
static int applib_settingsRemove(lua_State* L) {
    lua_settop(L, 1);
    const char* name = checkName(L);
    const bool removed = settingsOf(L).remove(name);
    if (removed) {
        noteChange(L, name);
    }
    lua_pushboolean(L, removed);
    return 1;
}

/**
 * The names of all settings of this plugin, sorted.
 *
 * @return string[]
 *
 * Example: for _, name in ipairs(xoj.settings.names()) do print(name) end
 */
static int applib_settingsNames(lua_State* L) {
    lua_newtable(L);
    lua_Integer n = 0;
    for (const std::string& name: settingsOf(L).names()) {
        lua_pushlstring(L, name.data(), name.size());
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::settingsFunctions[] = {{"get", applib_settingsGet},
                                                                        {"set", applib_settingsSet},
                                                                        {"remove", applib_settingsRemove},
                                                                        {"names", applib_settingsNames},
                                                                        {nullptr, nullptr}};

#endif
