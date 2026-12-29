/*
 * Xournal++
 *
 * Lua API, module xoj.tools: tools of the canvas
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find
#include <array>      // for array
#include <cmath>      // for isfinite
#include <memory>     // for make_shared
#include <string>     // for string
#include <utility>    // for move

#include "control/Control.h"                   // for Control
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "plugin/DocumentValues.h"             // for readColor
#include "plugin/Plugin.h"                     // for Plugin
#include "plugin/ScriptTool.h"                 // for ToolDefinition
#include "util/StringUtils.h"                  // for StringUtils

#include "Common.h"
#include "Options.h"
#include "Tables.h"

using xoj::plugin::ScriptError;
using xoj::plugin::ToolDefinition;
using xoj::plugin::api::booleanField;
using xoj::plugin::api::checkOwnId;
using xoj::plugin::api::keyField;
using xoj::plugin::api::requiredStringField;
using xoj::plugin::api::stringField;

namespace {

constexpr const char* FIELDS[] = {"id",          "label",     "press",   "move",        "release",
                                  "cancel",      "icon",      "cursor",  "color",       "widths",
                                  "accelerator", "canvasKey", "toolbar", "description", "deviceButtons"};

struct CursorName {
    const char* name;
    AVAILABLECURSORS cursor;
};
constexpr CursorName CURSORS[] = {{"crosshair", CRSR_TCROSS}, {"arrow", CRSR_ARROW}, {"pointer", CRSR_HAND2},
                                  {"text", CRSR_XTERM},       {"move", CRSR_MOVE},   {"none", CRSR_BLANK_CURSOR}};

/// Leaves the function on the stack, or nil
void functionField(lua_State* L, const char* key, bool needed) {
    const int type = lua_getfield(L, 1, key);
    if (type == LUA_TNIL && needed) {
        luaL_error(L, "A tool needs \"%s\", which must be a function", key);
    }
    if (type != LUA_TNIL && type != LUA_TFUNCTION) {
        luaL_error(L, "\"%s\" must be a function", key);
    }
}

std::shared_ptr<const LuaFunction> takeFunction(Plugin* plugin, lua_State* L, int index) {
    if (lua_isnil(L, index)) {
        return nullptr;
    }
    lua_pushvalue(L, index);
    return std::make_shared<const LuaFunction>(*plugin, L);
}

std::string orEmpty(const char* text) { return text ? text : ""; }

std::string idOfHandle(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    const char* id = lua_tostring(L, -1);
    if (!id) {
        luaL_error(L, "This is not a tool: call its functions with a colon, as in tool:remove()");
    }
    return id;
}

}  // namespace

/**
 * Adds a tool of the canvas. It is chosen like the other tools: from the menu of the plugin, the command palette, its
 * button at the end of the toolbar or a key. A plugin has at most 16.
 *
 * While the pen is down, `press` and `move` return the preview, which is painted over the page and is no part of the
 * document. `release` changes the document with xoj.document.edit(), which makes one undo step. Each function may run
 * for 50 milliseconds. `press`, `move` and `cancel` cannot change anything.
 *
 * app.getToolInfo("active") gives the type "none" while such a tool is chosen.
 *
 * The functions get `e` and `g`. `g` is a table which is new for each press, for what the script keeps during the
 * gesture. `e` has:
 *  - x, y: the place on the page, in points. start: {x, y} of the press
 *  - force: the pressure of the pen, 1 without one. device: "pen", "eraser", "mouse" or "touch"
 *  - shift, control, alt: whether the key is held
 *  - page, layer: the page of the press and its current layer
 *  - color, lineWidth: what the tool is set to, if it has "color" or "widths"
 * `cancel` gets only `g`: it is called instead of `release` when the gesture is broken off.
 *
 * The preview is a list of items. nil keeps the preview, false or an empty list removes it. An item is an element as
 * layer:insert() takes it (kind "shape" with "rectangle" or "ellipse", "text" with x, y, font and color, or "image"),
 * or a path, which only a preview has:
 * {kind = "path", points = {{x, y}, ...} or steps = {{"move", x, y}, {"line", x, y}, {"curve", x1, y1, x2, y2, x, y},
 * {"close"}}, close = boolean, color = color, lineWidth = number, fill = color, opacity = 0..1, fillOpacity = 0..1}
 *
 * @param opts {id:string, label:string, press:function, move:function, release:function, cancel:function, icon:string,
 * description:string, cursor:string, color:integer, widths:number[], accelerator:string, canvasKey:string,
 * toolbar:boolean, deviceButtons:boolean}
 *   `id`, `label` and `press` are needed, the others are optional
 *  - id: letters, digits, "-", "_" and "."; other tools of the plugin have other ids
 *  - icon: the name of an icon, or an image in the folder of the plugin
 *  - cursor: "crosshair" (default), "arrow", "pointer", "text", "move" or "none"
 *  - color: if given, the tool has a color of its own, which starts with this one
 *    and is chosen in the style bar
 *  - widths: five widths in points, from very fine to very thick. If given, the tool has a width of its own,
 *    which starts with the third one and is chosen in the style bar
 *  - accelerator, canvasKey: as of xoj.commands.add
 *  - toolbar: whether there is a button at the end of the toolbar (default: true)
 *  - deviceButtons: whether the preferences offer the tool for a button of the pen or the mouse (default: true)
 * @return Tool the tool. The field `id` is the id of the plugin, a dot and the given id
 *
 * Example:
 * local dot = xoj.tools.add{ id = "dot", label = "Dot",
 *                            press = function(e) return {{kind = "shape", shape = "ellipse",
 *                                                         x = e.x - 3, y = e.y - 3, width = 6, height = 6}} end }
 */
static int applib_toolsAdd(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    // A Lua error skips destructors: everything is checked before there are objects
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        if (std::find(std::begin(FIELDS), std::end(FIELDS), std::string_view(key)) == std::end(FIELDS)) {
            return luaL_error(L, "A tool has no field \"%s\"", key);
        }
        lua_pop(L, 1);
    }
    const char* id = requiredStringField(L, "id", "A tool");
    checkOwnId(L, id);
    const char* label = requiredStringField(L, "label", "A tool");
    const char* description = stringField(L, "description");
    const char* icon = stringField(L, "icon");
    const char* accelerator = keyField(L, "accelerator");
    const char* canvasKey = keyField(L, "canvasKey");
    const bool toolbar = booleanField(L, "toolbar", true);
    const bool deviceButtons = booleanField(L, "deviceButtons", true);
    AVAILABLECURSORS cursor = CRSR_TCROSS;
    if (const char* name = stringField(L, "cursor")) {
        const auto found = std::find_if(std::begin(CURSORS), std::end(CURSORS),
                                        [name](const CursorName& c) { return std::string_view(c.name) == name; });
        if (found == std::end(CURSORS)) {
            return luaL_error(L,
                              "There is no cursor \"%s\": there are \"crosshair\", \"arrow\", \"pointer\", "
                              "\"text\", \"move\" and \"none\"",
                              name);
        }
        cursor = found->cursor;
    }
    std::array<double, 5> widths{};
    const int widthsType = lua_getfield(L, 1, "widths");
    if (widthsType != LUA_TNIL) {
        if (widthsType != LUA_TTABLE || lua_rawlen(L, -1) != widths.size()) {
            return luaL_error(L, "\"widths\" must be a list of five numbers");
        }
        for (size_t i = 0; i < widths.size(); ++i) {
            lua_rawgeti(L, -1, static_cast<lua_Integer>(i + 1));
            widths[i] = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
            if (!std::isfinite(widths[i]) || widths[i] <= 0) {
                return luaL_error(L, "\"widths\" must be a list of five numbers above 0");
            }
            lua_pop(L, 1);
        }
    }
    const int colorType = lua_getfield(L, 1, "color");
    const int colorAt = lua_gettop(L);
    functionField(L, "press", true);
    const int press = lua_gettop(L);
    functionField(L, "move", false);
    functionField(L, "release", false);
    functionField(L, "cancel", false);

    std::string problem;
    {
        ToolDefinition def;
        def.id = plugin->getId() + "." + id;
        def.label = label;
        def.description = orEmpty(description);
        def.icon = icon ? icon : "applications-utilities-symbolic";
        def.accelerator = orEmpty(accelerator);
        def.canvasKey = orEmpty(canvasKey);
        def.toolbar = toolbar;
        def.deviceButtons = deviceButtons;
        def.cursor = cursor;
        if (widthsType != LUA_TNIL) {
            def.widths = widths;
        }
        if (colorType != LUA_TNIL) {
            def.color = xoj::plugin::readColor(L, colorAt);
        }
        if (StringUtils::endsWith(def.icon, ".svg") || StringUtils::endsWith(def.icon, ".png")) {
            def.icon = plugin->findImage(def.icon);
            if (def.icon.empty()) {
                problem = "There is no image \"" + std::string(icon) + "\" in the folder of the plugin";
            }
        }
        if (problem.empty()) {
            def.press = takeFunction(plugin, L, press);
            def.move = takeFunction(plugin, L, press + 1);
            def.release = takeFunction(plugin, L, press + 2);
            def.cancel = takeFunction(plugin, L, press + 3);
            const std::string fullId = def.id;
            if (const char* refused = plugin->addTool(std::move(def))) {
                problem = "The tool \"" + fullId + "\" cannot be added: " + refused;
            } else {
                lua_createtable(L, 0, 1);
                lua_pushlstring(L, fullId.data(), fullId.size());
                lua_setfield(L, -2, "id");
            }
        }
    }
    if (!problem.empty()) {
        throw ScriptError(problem);
    }
    luaL_setmetatable(L, xoj::plugin::api::TOOL_METATABLE);
    return 1;
}

/**
 * Chooses the tool, as a click on its button does.
 *
 * Example: dot:select()
 */
static int applib_toolSelect(lua_State* L) {
    controlWithWindow(L);  // its error would skip the destructor of a string
    const std::string id = idOfHandle(L);
    if (!Plugin::getPluginFromLua(L)->selectTool(id)) {
        throw ScriptError("The tool \"" + id + "\" was removed");
    }
    return 0;
}

/**
 * Takes the tool away. A gesture of it which is running ends, and none of its functions is called any more.
 *
 * Example: dot:remove()
 */
static int applib_toolRemove(lua_State* L) {
    const std::string id = idOfHandle(L);
    Plugin::getPluginFromLua(L)->removeTool(id);
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::toolsFunctions[] = {
        {"add", applib_toolsAdd, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT}, {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::toolMethods[] = {
        {"select", applib_toolSelect, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"remove", applib_toolRemove},
        {nullptr, nullptr}};

#endif
