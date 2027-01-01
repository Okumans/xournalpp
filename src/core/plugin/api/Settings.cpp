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
#include "gui/form/Field.h"             // for Field
#include "plugin/LuaJson.h"             // for toJson, pushJson
#include "plugin/Plugin.h"              // for Plugin
#include "plugin/PluginSettings.h"      // for PluginSettings
#include "util/Json.h"                  // for Value, parse

#include "Common.h"
#include "Forms.h"
#include "Options.h"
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
    plugin->getControl()->getEvents().noteSetting(plugin->getId(), name, plugin->getId());
}

constexpr const char* GROUP_KEY = "group";

}  // namespace

/**
 * Shows settings of this plugin to the user: on the page "Plugins" of the preferences, under a heading for each group.
 * What the user changes there is stored when the preferences are closed. The script reads it with xoj.settings.get(id),
 * which gives the default as long as nothing else was chosen, and hears of it by the event "settingsChanged".
 *
 * Call it while the plugin is loaded, before the first xoj.settings.get(). A plugin may add 16 groups.
 *
 * @param opts {fields:table[], title:string, description:string}
 *  - fields: 1 to 50, as in xoj.dialog. The id of a field is the name of the setting. `check` is asked when the user
 *    leaves the field and when the preferences are closed: a refused value is not stored
 *  - title: a heading, shown behind the name of the plugin
 *  - description: a text below the heading
 * @return SettingsGroup
 *
 * Example:
 * xoj.settings.add{ title = "Stamp",
 *                   fields = { { kind = "number", id = "stampWidth", label = "Width", min = 10, max = 400,
 *                                default = 48 } } }
 * local width = xoj.settings.get("stampWidth")
 */
static int applib_settingsAdd(lua_State* L) {
    static constexpr std::array KNOWN = {"fields", "title", "description"};
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    // A Lua error skips destructors: everything is checked before there are objects
    xoj::plugin::api::checkKnownFields(L, KNOWN.data(), KNOWN.size(), "A group of settings");
    const char* title = xoj::plugin::api::stringField(L, "title");
    const char* description = xoj::plugin::api::stringField(L, "description");
    lua_getfield(L, 1, "fields");

    PluginFieldGroup group;
    group.title = title ? title : "";
    group.description = description ? description : "";
    group.fields = xoj::plugin::api::readFields(L, -1, "xoj.settings.add");
    if (group.fields.empty()) {
        throw xoj::plugin::ScriptError("xoj.settings.add: \"fields\" needs at least one field");
    }
    if (const std::string problem = Plugin::getPluginFromLua(L)->addFields(group); !problem.empty()) {
        throw xoj::plugin::ScriptError("xoj.settings.add: " + problem);
    }
    lua_createtable(L, 0, 1);
    lua_pushinteger(L, group.number);
    lua_setfield(L, -2, GROUP_KEY);
    luaL_setmetatable(L, xoj::plugin::api::SETTINGS_GROUP_METATABLE);
    return 1;
}

/**
 * Takes the settings off the page. The stored values stay. Does nothing if that was done before.
 *
 * Example: group:remove()
 */
static int applib_settingsGroupRemove(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (lua_getfield(L, 1, GROUP_KEY) != LUA_TNUMBER) {
        return luaL_error(L, "This is not a group of settings: call its function with a colon, as in group:remove()");
    }
    Plugin::getPluginFromLua(L)->removeFields(static_cast<int>(lua_tointeger(L, -1)));
    return 0;
}

/**
 * Reads a setting of this plugin, see xoj.settings.set. Each call gives a new table.
 *
 * @param name string
 * @return any the value. For a field of xoj.settings.add always one of its kind: what is stored, put into its range, or
 * the default. For another name nil if there is none. If the stored text is broken, nil and what is wrong with it; it
 * stays as it is until the plugin sets or removes the setting.
 *
 * Example: local width = xoj.settings.get("width") or 100
 */
static int applib_settingsGet(lua_State* L) {
    lua_settop(L, 1);
    const char* name = checkName(L);
    // Before there are objects: this may raise a Lua error
    luaL_checkstack(L, xoj::plugin::JSON_STACK, "too deeply nested");

    const std::optional<std::string> text = settingsOf(L).get(name);
    if (const xoj::form::Field* field = Plugin::getPluginFromLua(L)->findField(name)) {
        const auto value = text ? json::parse(*text) : std::nullopt;
        xoj::plugin::pushJson(L, field->effective(value ? &*value : nullptr));
        return 1;
    }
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
 * For a field of xoj.settings.add, a value which the field cannot have is an error. Its `check` is not asked. Calling
 * this from the "check" of a field is an error.
 *
 * @param name string 1 to 128 bytes of valid text
 * @param value any
 *
 * Example: xoj.settings.set("recent", { "a.pdf", "b.pdf" })
 */
static int applib_settingsSet(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "xoj.settings.set");
    lua_settop(L, 2);
    const char* name = checkName(L);
    luaL_argcheck(L, !lua_isnil(L, 2), 2, "nil cannot be stored: use xoj.settings.remove(name)");
    bool changed = false;
    bool failed = false;
    {  // lua_error() skips destructors
        std::string problem;
        std::optional<std::string> text;
        if (const xoj::form::Field* field = Plugin::getPluginFromLua(L)->findField(name)) {
            const auto given = xoj::plugin::toJsonValue(L, 2, PluginSettings::MAX_VALUE_BYTES, problem);
            const auto value = given ? field->accept(*given) : std::nullopt;
            if (!value) {
                throw xoj::plugin::ScriptError("the setting \"" + std::string(name) + "\" must be " +
                                               field->describeValues());
            }
            text = json::write(*value);
        } else {
            text = xoj::plugin::toJson(L, 2, PluginSettings::MAX_VALUE_BYTES, problem);
        }
        if (text) {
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
 * Forgets a setting. A field of xoj.settings.add has its default then.
 *
 * @param name string
 * @return boolean whether there was one
 *
 * Example: xoj.settings.remove("recent")
 */
static int applib_settingsRemove(lua_State* L) {
    xoj::plugin::refuseInCheck(L, "xoj.settings.remove");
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

const xoj::plugin::api::ApiReg xoj::plugin::api::settingsFunctions[] = {
        {"add", applib_settingsAdd, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_DRAWING},
        {"get", applib_settingsGet, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"set", applib_settingsSet},
        {"remove", applib_settingsRemove},
        {"names", applib_settingsNames, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::settingsGroupMethods[] = {
        {"remove", applib_settingsGroupRemove, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_DRAWING},
        {nullptr, nullptr}};

#endif
