/*
 * Xournal++
 *
 * Lua API, module xoj: commands of the plugin
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>   // for make_shared
#include <string>   // for string
#include <utility>  // for move

#include "control/Control.h"                   // for Control
#include "control/actions/ActionDatabase.h"    // for ActionDatabase
#include "control/commands/CanvasShortcut.h"   // for parseShortcut
#include "control/commands/CommandRegistry.h"  // for CommandRegistry, CommandSpec
#include "enums/Action.enum.h"                 // for Action_fromString
#include "plugin/Plugin.h"                     // for Plugin
#include "util/StringUtils.h"                  // for StringUtils

#include "Common.h"
#include "Tables.h"

namespace {

/// Leaves the field on the stack, so that the text stays valid. nullptr if there is none
const char* stringField(lua_State* L, const char* key) {
    const int type = lua_getfield(L, 1, key);
    if (type != LUA_TNIL && type != LUA_TSTRING) {
        luaL_error(L, "\"%s\" must be a string", key);
    }
    return lua_tostring(L, -1);
}

const char* requiredStringField(lua_State* L, const char* key) {
    const char* text = stringField(L, key);
    if (!text || !*text) {
        luaL_error(L, "A command needs \"%s\"", key);
    }
    return text;
}

const char* keyField(lua_State* L, const char* key) {
    const char* text = stringField(L, key);
    if (text && !xoj::commands::parseShortcut(text)) {
        luaL_error(L, "\"%s\" is not a key: \"%s\"", key, text);
    }
    return text;
}

bool booleanField(lua_State* L, const char* key, bool fallback) {
    const int type = lua_getfield(L, 1, key);
    if (type != LUA_TNIL && type != LUA_TBOOLEAN) {
        luaL_error(L, "\"%s\" must be true or false", key);
    }
    const bool value = type == LUA_TNIL ? fallback : lua_toboolean(L, -1);
    lua_pop(L, 1);
    return value;
}

std::string orEmpty(const char* text) { return text ? text : ""; }

/// The id in the handle at index 1. A Lua error if the command is not there any more
const char* checkHandle(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    const char* id = lua_tostring(L, -1);
    if (!id) {
        luaL_error(L, "This is not a command: call its functions with a colon, as in command:setLabel(\"...\")");
    }
    if (!Plugin::getPluginFromLua(L)->hasCommand(id)) {
        luaL_error(L, "The command \"%s\" was removed", id);
    }
    return id;
}

CommandRegistry& registryOf(lua_State* L) { return Plugin::getPluginFromLua(L)->getControl()->getCommands(); }

}  // namespace

/**
 * Adds a command: it appears in the menu of the plugin and in the command palette. This can be called at any time.
 *
 * @param opts {id:string, label:string, run:function, description:string, icon:string, accelerator:string,
 * canvasKey:string, menuPath:string, toolbar:boolean, checked:boolean, enabled:boolean}
 *   `id`, `label` and `run` are needed, the others are optional
 *  - id: letters, digits, "-", "_" and "."; other commands of the plugin have other ids
 *  - run: the function which is called. If the command is a switch, it gets whether the switch is on now
 *  - description: the tooltip of the toolbar button (default: the label)
 *  - icon: the name of an icon, or an image in the folder of the plugin, such as "icons/focus.svg". The colors of an
 *    image whose name ends with "-symbolic.svg" follow the theme.
 *  - accelerator: keys which work in the whole window, such as "<Control><Shift>F9"
 *  - canvasKey: a key which works while the canvas has the keyboard and no text is written, such as "j"
 *  - menuPath: submenus in the menu of the plugin, such as "Tools/Custom"
 *  - toolbar: whether there is a button at the end of the toolbar (default: false). A layout in toolbar.ini can give it
 *    another place, with the name "Plugin::" and the id of the result.
 *  - checked: if it is given, the command is a switch, and this is its state
 *  - enabled: whether the command can be used (default: true)
 * @return Command the command. The field `id` is the name of the plugin, a dot and the given id
 *
 * Example:
 * local focus = xoj.commands.add{ id = "toggle", label = "Focus mode", checked = false, toolbar = true,
 *                                 icon = "focus-symbolic.svg", accelerator = "<Control><Shift>F9",
 *                                 run = function(on) print(on and "focus" or "no focus") end }
 */
static int applib_commandsAdd(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    // A Lua error skips destructors: everything is checked before there are objects
    const char* id = requiredStringField(L, "id");
    for (const char* c = id; *c; ++c) {
        if (!g_ascii_isalnum(*c) && *c != '-' && *c != '_' && *c != '.') {
            return luaL_error(L, "The id \"%s\" has other characters than letters, digits, \"-\", \"_\" and \".\"", id);
        }
    }
    const char* label = requiredStringField(L, "label");
    const char* description = stringField(L, "description");
    const char* icon = stringField(L, "icon");
    const char* accelerator = keyField(L, "accelerator");
    const char* canvasKey = keyField(L, "canvasKey");
    const char* menuPath = stringField(L, "menuPath");
    const bool toolbar = booleanField(L, "toolbar", false);
    const bool checked = booleanField(L, "checked", false);
    const bool enabled = booleanField(L, "enabled", true);
    const bool isSwitch = lua_getfield(L, 1, "checked") != LUA_TNIL;

    lua_newtable(L);  // the result
    luaL_setmetatable(L, xoj::plugin::api::COMMAND_METATABLE);

    if (lua_getfield(L, 1, "run") != LUA_TFUNCTION) {
        return luaL_error(L, "A command needs \"run\", which must be a function");
    }

    bool imageMissing = false;
    {
        CommandSpec spec;
        spec.id = id;
        spec.label = label;
        spec.description = orEmpty(description);
        spec.icon = orEmpty(icon);
        spec.accelerator = orEmpty(accelerator);
        spec.canvasKey = orEmpty(canvasKey);
        spec.menuPath = orEmpty(menuPath);
        spec.toolbarName = toolbar ? id : "";
        spec.enabled = enabled;
        if (isSwitch) {
            spec.checked = checked;
        }
        if (StringUtils::endsWith(spec.icon, ".svg") || StringUtils::endsWith(spec.icon, ".png")) {
            spec.icon = plugin->findImage(spec.icon);
            imageMissing = spec.icon.empty();
        }
        if (!imageMissing) {
            auto run = std::make_shared<LuaFunction>(plugin->getLuaState(), L);  // takes it off the stack
            const std::string fullId = plugin->addCommand(std::move(spec), std::move(run));
            lua_pushlstring(L, fullId.data(), fullId.size());
        }
    }
    if (imageMissing) {
        return luaL_error(L, "There is no image \"%s\" in the folder of the plugin", icon);
    }
    if (lua_rawlen(L, -1) == 0) {
        return luaL_error(L, "There is a command with the id \"%s\" already", id);
    }
    lua_setfield(L, -2, "id");
    return 1;
}

/**
 * Runs a command of any plugin, or a built-in action which needs no value.
 *
 * @param id string the field `id` of a command, or an Action
 * @return boolean whether it was run: false if there is none, if it needs a value, or if it is disabled
 *
 * Example: xoj.commands.run("zoom-in")
 */
static int applib_commandsRun(lua_State* L) {
    const char* id = luaL_checkstring(L, 1);
    if (const auto action = Action_fromString(id)) {
        xoj::plugin::requireActionPermission(L, Plugin::getPluginFromLua(L)->getControl(), *action,
                                             "xoj.commands.run()");
    }
    lua_pushboolean(L, registryOf(L).run(id));
    return 1;
}

/**
 * Changes the text of the command in the menu, in the command palette and in the tooltip of its button, unless it has a
 * description.
 *
 * @param label string
 *
 * Example: focus:setLabel("Leave focus mode")
 */
static int applib_commandSetLabel(lua_State* L) {
    const char* id = checkHandle(L);
    const char* label = luaL_checkstring(L, 2);
    luaL_argcheck(L, *label, 2, "the label must not be empty");
    registryOf(L).setLabel(id, label);
    return 0;
}

/**
 * Greys the command out, or makes it available again.
 *
 * @param enabled boolean
 *
 * Example: focus:setEnabled(false)
 */
static int applib_commandSetEnabled(lua_State* L) {
    const char* id = checkHandle(L);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    registryOf(L).setEnabled(id, lua_toboolean(L, 2));
    return 0;
}

/**
 * Sets the state of a switch, without running the command.
 *
 * @param checked boolean
 *
 * Example: focus:setChecked(true)
 */
static int applib_commandSetChecked(lua_State* L) {
    const char* id = checkHandle(L);
    luaL_checktype(L, 2, LUA_TBOOLEAN);
    if (!registryOf(L).find(id)->spec.checked) {
        return luaL_error(L, "The command \"%s\" is not a switch: it was added without \"checked\"", id);
    }
    registryOf(L).setChecked(id, lua_toboolean(L, 2));
    return 0;
}

/**
 * Takes the command off the menu, the toolbar and the keys. Its other functions cannot be called after this.
 *
 * Example: focus:remove()
 */
static int applib_commandRemove(lua_State* L) {
    Plugin::getPluginFromLua(L)->removeCommand(checkHandle(L));
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::commandsFunctions[] = {
        {"add", applib_commandsAdd},
        {"run", applib_commandsRun, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::commandMethods[] = {{"setLabel", applib_commandSetLabel},
                                                                     {"setEnabled", applib_commandSetEnabled},
                                                                     {"setChecked", applib_commandSetChecked},
                                                                     {"remove", applib_commandRemove},
                                                                     {nullptr, nullptr}};

#endif
