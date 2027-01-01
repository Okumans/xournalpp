/*
 * Xournal++
 *
 * Lua API, application library: actions, tools and colours
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstring>
#include <limits>  // for numeric_limits
#include <sstream>

#include <gtk/gtk.h>
#include <stdint.h>

#include "control/Control.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"               // for ToolSize, ToolType
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/settings/Settings.h"
#include "control/toolstyle/StyleController.h"  // for StyleController
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for Palette
#include "model/Font.h"
#include "model/StrokeStyle.h"
#include "plugin/Plugin.h"
#include "util/StringUtils.h"
#include "util/raii/GVariantSPtr.h"
#include "util/safe_casts.h"  // for round_cast, as_signed, as_unsigned

#include "Common.h"
#include "Tables.h"

/**
 * Helper function to convert Lua stack items to GVariant*
 * Returns a floating reference to a new GVariant instance.
 */
static GVariant* lua_to_gvariant(lua_State* L, int idx, const GVariantType* typeHint) {
    if (!typeHint) {
        return nullptr;
    }
    std::string typeString =
            std::string(g_variant_type_peek_string(typeHint), g_variant_type_get_string_length(typeHint));
    if (typeString.length() > 1) {
        g_warning("Unsupported type: %s", typeString.c_str());
        return nullptr;
    }
    const char* luaTypeName = lua_typename(L, lua_type(L, idx));

    switch (typeString[0]) {
        case 'b':  // Expecting boolean
            return g_variant_new_boolean(lua_toboolean(L, idx));
        case 'i':  // Expecting int32
            if (!lua_isinteger(L, idx) || lua_tointeger(L, idx) < std::numeric_limits<int32_t>::min() ||
                lua_tointeger(L, idx) > std::numeric_limits<int32_t>::max()) {
                luaL_error(L, "Expected: int32, provided: %s", luaTypeName);
            }
            return g_variant_new_int32(lua_tointeger(L, idx));
        case 't':  // Expecting uint64
            if (!lua_isinteger(L, idx)) {
                luaL_error(L, "Expected: uint64, provided: %s", luaTypeName);
            }
            return g_variant_new_uint64(as_unsigned(lua_tointeger(L, idx)));
        case 'u':  // Expecting uint32 (Color)
            if (!lua_isinteger(L, idx)) {
                luaL_error(L, "Expected: uint32, provided: %s", luaTypeName);
            }
            return g_variant_new_uint32(as_unsigned(lua_tointeger(L, idx)));
        case 'd':  // Expecting double
            if (!lua_isnumber(L, idx)) {
                luaL_error(L, "Expected double, provided: %s", luaTypeName);
            }
            return g_variant_new_double(lua_tonumber(L, idx));
        case 's':  // Expecting string
            if (!lua_isstring(L, idx)) {
                luaL_error(L, "Expected string, provided: %s", luaTypeName);
            }
            return g_variant_new_string(lua_tostring(L, idx));
        default:
            g_warning("Unhandled type: %s", typeString.c_str());
            return nullptr;
    }
}

static void lua_push_gvariant(lua_State* L, GVariant* state, const GVariantType* typeHint) {
    if (!state || !typeHint) {
        lua_pushnil(L);
        return;
    }
    std::string typeString =
            std::string(g_variant_type_peek_string(typeHint), g_variant_type_get_string_length(typeHint));
    if (typeString.length() > 1) {
        g_warning("Unsupported type: %s", typeString.c_str());
        lua_pushnil(L);
        return;
    }

    switch (typeString[0]) {
        case 'b':  // Expecting boolean
            lua_pushboolean(L, getGVariantValue<bool>(state));
            break;
        case 'i':  // Expecting int32
            lua_pushinteger(L, getGVariantValue<int32_t>(state));
            break;
        case 't':  // Expecting uint64
            lua_pushinteger(L, getGVariantValue<uint64_t>(state));
            break;
        case 'u':  // Expecting uint32
            lua_pushinteger(L, getGVariantValue<uint32_t>(state));
            break;
        case 'd':  // Expecting double
            lua_pushnumber(L, getGVariantValue<double>(state));
            break;
        case 's':  // Expecting string
            lua_pushstring(L, getGVariantValue<const char*>(state));
            break;
        default:
            g_warning("Unhandled type: %s", typeString.c_str());
            lua_pushnil(L);
    }
}

/***
 * Change the action's state, triggering callbacks. Actions with state from an enum
 * (like ToolType, ToolSize, EraserSize, OrderChange) should be accessed via the app.C
 * table of constants for consistency between different versions of Xournal++
 * @param action Action
 * @param state any
 *
 * Example 1: app.changeActionState("select-tool",  app.C.Tool_text)
 * Example 2: app.changeActionState("set-layout-vertical", false)
 * Example 3: app.changeActionState("set-columns-or-rows", -3)      # 3 rows
 * Example 4: app.changeActionState("tool-color", 0xff0000)         # red color
 * Example 5: app.changeActionState("zoom", 2.25)
 * Example 6: app.changeActionState("tool-pen-line-style", "cust: 1 5 3 5")
 */
static int applib_changeActionState(lua_State* L) {
    const char* actionStr = luaL_checkstring(L, 1);
    if (actionStr == nullptr) {
        return luaL_error(L, "Missing action!");
    }
    auto optAction = Action_fromString(actionStr);
    if (!optAction) {
        return luaL_error(L, "Invalid action name: \"%s\"", actionStr);
    }
    Action action = optAction.value();
    Control* control = controlWithWindow(L);
    xoj::plugin::requireActionPermission(L, control, action, "app.changeActionState()");
    auto* actionDB = control->getActionDatabase();
    auto gActionSPtr = actionDB->getAction(action);
    GAction* gAction = G_ACTION(gActionSPtr.get());
    if (!gAction) {
        return luaL_error(L, "Action \"%s\" is unavailable!", actionStr);
    }

    auto* type = g_action_get_state_type(gAction);
    if (!type) {
        return luaL_error(L, "Action \"%s\" is stateless!", actionStr);
    }
    GVariant* state = lua_to_gvariant(L, 2, type);
    if (state && !ActionDatabase::acceptsValue(action, state)) {
        g_variant_unref(g_variant_ref_sink(state));
        return luaL_error(L, "Value out of range for the action \"%s\"", actionStr);
    }

    actionDB->fireChangeActionState(action, state);
    return 0;
}

/***
 * Get the action's state. For actions with state from an enum
 * (like ToolType, ToolSize, EraserSize, OrderChange) the return value should
 * be compared to the app.C table of constants for consistency between different
 * versions of Xournal++
 * @param action Action
 *
 * Example 1: if app.getActionState("select-tool") == app.C.Tool_text then
 *               print("Currently the text tool is selected")
 *            end
 * Example 2: app.getActionState("set-layout-vertical")    -- whether the layout is vertical or not
 * Example 3: app.getActionState("set-columns-or-rows")    -- number of columns (positive values) or rows (negative
 * values) Example 4: app.getActionState("tool-color")             -- current color Example 5:
 * app.getActionState("zoom")                   -- current zoom value Example 6:
 * app.getActionState("tool-pen-line-style")    -- current pen line style (as a string)
 */
static int applib_getActionState(lua_State* L) {
    const char* actionStr = luaL_checkstring(L, 1);
    if (actionStr == nullptr) {
        return luaL_error(L, "Missing action!");
    }
    auto optAction = Action_fromString(actionStr);
    if (!optAction) {
        return luaL_error(L, "Invalid action name: \"%s\"", actionStr);
    }
    Action action = optAction.value();
    Control* control = controlWithWindow(L);
    auto* actionDB = control->getActionDatabase();
    auto gActionSPtr = actionDB->getAction(action);
    GAction* gAction = G_ACTION(gActionSPtr.get());
    if (!gAction) {
        lua_pushnil(L);
        return 1;
    }
    xoj::util::GVariantSPtr state(g_action_get_state(gAction), xoj::util::adopt);
    auto* type = g_action_get_state_type(gAction);
    lua_push_gvariant(L, state.get(), type);
    return 1;
}

/***
 * Activate the action, triggering callbacks. Actions with state from an enum
 * (like ToolType, ToolSize, EraserSize, OrderChange) should be accessed via the app.C
 * table of constants for consistency between different versions of Xournal++
 * @param action Action
 * @param state nil | any
 *
 * Example 1: app.activateAction("arrange-selection-order", app.C.OrderChange.bringForward)
 * Example 2: app.activateAction("setsquare")
 * Example 3: app.activateAction("tool-fill")
 */
static int applib_activateAction(lua_State* L) {
    const char* actionStr = luaL_checkstring(L, 1);
    if (actionStr == nullptr) {
        return luaL_error(L, "Missing action!");
    }
    auto optAction = Action_fromString(actionStr);
    if (!optAction) {
        return luaL_error(L, "Invalid action name: \"%s\"", actionStr);
    }
    Action action = optAction.value();
    Control* control = controlWithWindow(L);
    xoj::plugin::requireActionPermission(L, control, action, "app.activateAction()");
    auto* actionDB = control->getActionDatabase();
    GAction* gAction = G_ACTION(actionDB->getAction(action).get());

    auto* type = g_action_get_parameter_type(gAction);
    GVariant* state = lua_to_gvariant(L, 2, type);
    if (state && !ActionDatabase::acceptsValue(action, state)) {
        g_variant_unref(g_variant_ref_sink(state));
        return luaL_error(L, "Value out of range for the action \"%s\"", actionStr);
    }
    if (state) {
        actionDB->fireActivateAction(action, state);
    } else {
        actionDB->fireActivateAction(action);
    }
    return 0;
}

/**
 * Query all colors of the current palette.
 *
 * @return {color: integer, name: string}[] options
 *
 * Example: palette = app.getColorPalette()
 * possible return value:
 * {
 *     [1] = {color = 0xffffff, name = "white" },
 *     [2] = {color = 0x000000, name = "black" },
 *     [3] = {color = 0xdc8a78, name = "Rosewater" },
 * }
 *
 */
static int applib_getColorPalette(lua_State* L) {
    // discard any extra arguments passed in
    lua_settop(L, 0);

    Plugin* plugin = Plugin::getPluginFromLua(L);
    const Palette& palette = plugin->getControl()->getPalette();


    lua_newtable(L);  // return table
    for (size_t i = 0; i < palette.size(); i++) {
        lua_pushinteger(L, as_signed(i) + 1);  // index in return table
        lua_newtable(L);                       // item table

        const auto& col = palette.getColorAt(i);
        lua_pushstring(L, col.getName().c_str());
        lua_setfield(L, -2, "name");
        lua_pushinteger(L, as_signed(uint32_t(col.getColor()) & 0xffffffU));
        lua_setfield(L, -2, "color");

        lua_settable(L, -3);
    }
    return 1;
}

/**
 * Change color of a specified tool or of the current tool
 *
 * @param opts {color: integer, tool: string, selection: boolean} options (`selection=true` -> new color applies to
 * active selection as well, `tool=nil` (unset) -> currently active tool is being used)
 *
 * Example 1: app.changeToolColor({["color"] = 0xff00ff, ["tool"] = "PEN"})
 * changes the color of the pen tool to violet without applying this change to the current selection
 *
 * Example 2: app.changeToolColor({["color"] = 0xff0000, ["selection"] = true })
 * changes the color of the current tool to red and also applies it to the current selection if there is one
 */
static int applib_changeToolColor(lua_State* L) {

    // discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);

    lua_getfield(L, 1, "selection"); /* either true or false, for changing selection color
                                       defaults to false*/
    lua_getfield(L, 1, "tool");      /* "pen", "highlighter", "text"
                                      "select_rect", "select_object", "select_region"
                                      if omitted, current Tool is used */
    lua_getfield(L, 1, "color");     // an RGB hex code defining the color
    // stack now has following:
    //    1 = {["color"] = 0xff00ff, ["tool"] = "PEN", ["selection"] = true}
    //   -3 = true
    //   -2 = "pen"
    //   -1 = 0xff0077

    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* ctrl = plugin->getControl();
    ToolHandler* toolHandler = ctrl->getToolHandler();

    bool selection = false;
    if (lua_isboolean(L, -3)) {
        selection = lua_toboolean(L, -3);
    } else if (!lua_isnil(L, -3)) {
        return luaL_error(L, ""
                             "selection"
                             " key should be a boolean value (or nil)");
    }
    if (selection) {
        xoj::plugin::requirePermission(L, xoj::plugin::Permission::EDIT, "app.changeToolColor() with selection = true");
    }

    ToolType toolType = toolHandler->getToolType();
    const char* toolStr = luaL_optstring(L, -2, nullptr);
    if (toolStr != nullptr) {
        toolType = toolTypeFromString(toolStr);
        if (toolType == TOOL_NONE) {  // for backwards compatibility
            toolType = toolTypeFromString(StringUtils::toLowerCase(toolStr));
        }
    }

    if (toolType == TOOL_NONE) {
        lua_pop(L, 3);
        return luaL_error(L, "tool \"%s\" is not valid or no tool has been selected",
                          toolTypeToString(toolType).data());
    }

    uint32_t color = 0x000000;
    if (lua_isinteger(L, -1)) {
        color = static_cast<uint32_t>(as_unsigned(lua_tointeger(L, -1)));
        if (color > 0xffffff) {
            std::stringstream msg;
            msg << "Color 0x" << std::hex << color << " is too large. Use 0xRRGGBB format.";
            return luaL_error(L, "%s", msg.str().c_str());  // Lua's formats have no %x for hex numbers
        }
    } else if (!lua_isnil(L, -1)) {
        return luaL_error(L, " "
                             "color"
                             " key should be an RGB hex code in the form 0xRRGGBB (or nil)");
    }

    Tool& tool = toolHandler->getTool(toolType);

    if (tool.hasCapability(TOOL_CAP_COLOR)) {
        uint8_t currentAlpha = tool.getColor().alpha;
        Color newColor = Color(color | (static_cast<uint32_t>(currentAlpha) << 24));
        tool.setColor(newColor);
        ctrl->getStyleController().toolColorChanged();
        if (selection) {
            ctrl->getStyleController().changeColorOfSelection();
        }
    } else {
        return luaL_error(L, "tool \"%s\" has no color capability", toolTypeToString(toolType).data());
    }

    return 0;
}

/*
 * pushes an rectangle (width, height, x, y) to the lua stack as a new table
 * in most cases you'll want to do a
 * lua_newtable(L);  // create rectangle table
 * before and a
 * lua_setfield(L, -2, "rectangleTable");  // add rectangle table to other table
 * after this function
 */
static void pushRectangleHelper(lua_State* L, xoj::util::Rectangle<double> rect) {
    lua_pushnumber(L, rect.width);
    lua_setfield(L, -2, "width");
    lua_pushnumber(L, rect.height);
    lua_setfield(L, -2, "height");
    lua_pushnumber(L, rect.x);
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, rect.y);
    lua_setfield(L, -2, "y");
}

/**
 * Returns a table encoding all info on the chosen tool (active, pen, highlighter, eraser or text) in a Lua table.
 *
 * @param tool string tool to get the information for
 * @return {} info varies a lot depending on the tool
 *
 * The Lua table will be of one of the following shapes
 *
 * for pen:
 * {
 *   "size" = {
 *     name = string.
 *     value = number
 *   }
 *   "color" = integer
 *   "filled" = bool
 *   "fillOpacity" = integer (0 to 255)
 *   "drawingType" = string
 *   "lineStyle" = string
 * }
 *
 * See /src/control/ToolEnums.cpp for possible values of "size.name".
 *
 * for text:
 * {
 *   "font" = {
 *     name = string.
 *     size = number
 *   }
 *   "color" = integer
 * }
 *
 * for active tool:
 * {
 *   "type" = string
 *   "size" = {
 *     name = string.
 *     value = number
 *   }
 *   "color" = integer
 *   "fillOpacity" = integer (0 to 255)
 *   "drawingType" = string
 *   "lineStyle" = string
 * }
 *
 * See /src/control/ToolEnums.cpp for possible values of "type", "size.name", "drawingType" and "lineStyle".
 *
 * for eraser:
 * {
 *   "type" = string
 *   "size" = {
 *     name = string.
 *     value = number
 *   }
 * }
 *
 * See /src/control/ToolEnums.cpp for possible values of "type" and "size.name".
 *
 * for highlighter:
 * {
 *   "size" = {
 *     name = string.
 *     value = number
 *   }
 *   "color" = integer
 *   "filled" = bool
 *   "fillOpacity" = integer (0 to 255)
 *   "drawingType" = string
 * }
 *
 * See /src/control/ToolEnums.cpp for possible values of "size.name".
 *
 * for selection:
 * {
 *   -- bounding box as drawn in the UI (includes padding on all sides)
 *   "boundingBox" = {
 *      "width"  = number
 *      "height" = number
 *      "x"      = number
 *      "y"      = number
 *   }
 *   -- same as "boundingBox" but the state before any transformation was applied
 *   "originalBounds" = {
 *      "width"  = number
 *      "height" = number
 *      "x"      = number
 *      "y"      = number
 *   }
 *   -- bounds used for snapping (doesn't include padding and doesn't account to line width)
 *   -- for more information see https://github.com/xournalpp/xournalpp/pull/4359#issuecomment-1304395011
 *   "snappedBounds" = {
 *      "width"  = number
 *      "height" = number
 *      "x"      = number
 *      "y"      = number
 *   }
 *   "rotation" = number
 * }
 *
 * Example 1: local penInfo = app.getToolInfo("pen")
 *            local sizeName = penInfo["size"]["name"]
 *            local opacity = penInfo["fillOpacity"]
 * *
 * Example 2: local font = app.getToolInfo("text")["font"]
 *            local fontname = font["name"]
 *            local fontsize = font["size"]
 *
 * Example 3: local color = app.getToolInfo("text")["color"]
 *            local red = color >> 16 & 0xff
 *            local green = color >> 8 & 0xff
 *            local blue = color & 0xff
 *
 * Example 4: local activeToolInfo = app.getToolInfo("active")
 *            local thickness = activeToolInfo["size"]["value"]
 *            local drawingType = activeToolInfo["drawingType"]
 *
 * Example 5: local eraserInfo = app.getToolInfo("eraser")
 *            local type = eraserInfo["type"]
 *            local size = eraserInfo["size"]
 *            local sizeName = size["name"]
 *            local thickness = size["value"]
 *
 * Example 6: local highlighterInfo = app.getToolInfo("highlighter")
 *            local sizeName = highlighterInfo["size"]["name"]
 *            local opacity = highlighterInfo["fillOpacity"]
 *
 * Example 7: local selectionInfo = app.getToolInfo("selection")
 *            local rotation = selectionInfo["rotation"]
 *            local boundingX = selectionInfo["boundingBox"]["x"]
 *            local snappedBoundsWidth = selectionInfo["snappedBounds"]["width"]
 */
static int applib_getToolInfo(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    ToolHandler* toolHandler = control->getToolHandler();

    // discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TSTRING);

    const char* mode = luaL_checkstring(L, -1);
    lua_newtable(L);  // return table

    // stack now has following:
    //    1 = mode
    //   -1 = table to be returned

    if (strcmp(mode, "active") == 0) {
        auto toolType = toolTypeToString(toolHandler->getToolType());

        auto toolSize = toolSizeToString(toolHandler->getSize());
        double thickness = toolHandler->getThickness();

        Color color = toolHandler->getColor();
        int fillOpacity = toolHandler->getFill();
        auto drawingType = drawingTypeToString(toolHandler->getDrawingType());
        auto lineStyle = StrokeStyle::formatStyle(toolHandler->getLineStyle());


        lua_pushstring(L, toolType.data());  // value
        lua_setfield(L, -2, "type");         // insert

        lua_newtable(L);  // beginning of "size" table

        lua_pushstring(L, toolSize.data());  // value
        lua_setfield(L, -2, "name");         // insert

        lua_pushnumber(L, thickness);  // value
        lua_setfield(L, -2, "value");  // insert

        lua_setfield(L, -2, "size");  // end of "size" table

        lua_pushinteger(L, as_signed(uint32_t(color) & 0xffffffU));  // value
        lua_setfield(L, -2, "color");                                // insert

        lua_pushinteger(L, fillOpacity);     // value
        lua_setfield(L, -2, "fillOpacity");  // insert

        lua_pushstring(L, drawingType.data());  // value
        lua_setfield(L, -2, "drawingType");     // insert

        lua_pushstring(L, lineStyle.data());  // value
        lua_setfield(L, -2, "lineStyle");     // insert
    } else if (strcmp(mode, "pen") == 0) {
        auto size = toolSizeToString(toolHandler->getPenSize());
        double thickness = toolHandler->getToolThickness(TOOL_PEN)[toolSizeFromString(size.data())];

        int fillOpacity = toolHandler->getPenFill();
        bool filled = toolHandler->getPenFillEnabled();

        Tool& tool = toolHandler->getTool(TOOL_PEN);
        Color color = tool.getColor();
        auto drawingType = drawingTypeToString(tool.getDrawingType());
        std::string lineStyle = StrokeStyle::formatStyle(tool.getLineStyle());

        lua_newtable(L);  // beginning of "size" table

        lua_pushstring(L, size.data());  // value
        lua_setfield(L, -2, "name");     // insert

        lua_pushnumber(L, thickness);  // value
        lua_setfield(L, -2, "value");  // insert

        lua_setfield(L, -2, "size");  // end of "size" table

        lua_pushinteger(L, as_signed(uint32_t(color) & 0xffffffU));  // value
        lua_setfield(L, -2, "color");                                // insert

        lua_pushstring(L, drawingType.data());  // value
        lua_setfield(L, -2, "drawingType");     // insert

        lua_pushstring(L, lineStyle.c_str());  // value
        lua_setfield(L, -2, "lineStyle");      // insert

        lua_pushboolean(L, filled);     // value
        lua_setfield(L, -2, "filled");  // insert

        lua_pushinteger(L, fillOpacity);     // value
        lua_setfield(L, -2, "fillOpacity");  // insert
    } else if (strcmp(mode, "highlighter") == 0) {
        auto size = toolSizeToString(toolHandler->getHighlighterSize());
        double thickness = toolHandler->getToolThickness(TOOL_HIGHLIGHTER)[toolSizeFromString(size.data())];

        int fillOpacity = toolHandler->getHighlighterFill();
        bool filled = toolHandler->getHighlighterFillEnabled();

        Tool& tool = toolHandler->getTool(TOOL_HIGHLIGHTER);
        Color color = tool.getColor();
        auto drawingType = drawingTypeToString(tool.getDrawingType());

        lua_newtable(L);  // beginning of "size" table

        lua_pushstring(L, size.data());  // value
        lua_setfield(L, -2, "name");     // insert

        lua_pushnumber(L, thickness);  // value
        lua_setfield(L, -2, "value");  // insert

        lua_setfield(L, -2, "size");  // end of "size" table

        lua_pushinteger(L, as_signed(uint32_t(color) & 0xffffffU));  // value
        lua_setfield(L, -2, "color");                                // insert

        lua_pushstring(L, drawingType.data());  // value
        lua_setfield(L, -2, "drawingType");     // insert

        lua_pushboolean(L, filled);     // value
        lua_setfield(L, -2, "filled");  // insert

        lua_pushinteger(L, fillOpacity);     // value
        lua_setfield(L, -2, "fillOpacity");  // insert
    } else if (strcmp(mode, "eraser") == 0) {
        auto type = eraserTypeToString(toolHandler->getEraserType());

        auto size = toolSizeToString(toolHandler->getEraserSize());
        double thickness = toolHandler->getToolThickness(ToolType::TOOL_ERASER)[toolSizeFromString(size.data())];

        lua_pushstring(L, type.data());  // value
        lua_setfield(L, -2, "type");     // insert

        lua_newtable(L);  // beginning of "size" table

        lua_pushstring(L, size.data());  // value
        lua_setfield(L, -2, "name");     // insert

        lua_pushnumber(L, thickness);  // value
        lua_setfield(L, -2, "value");  // insert

        lua_setfield(L, -2, "size");  // end of "size" table
    } else if (strcmp(mode, "text") == 0) {
        Settings* settings = control->getSettings();
        XojFont& font = settings->getFont();
        std::string fontname = font.getName();
        double size = font.getSize();

        Tool& tool = toolHandler->getTool(TOOL_TEXT);
        Color color = tool.getColor();

        lua_newtable(L);  // font table

        lua_pushstring(L, fontname.c_str());  // value
        lua_setfield(L, -2, "name");          // insert

        lua_pushnumber(L, size);      // value
        lua_setfield(L, -2, "size");  // insert

        lua_setfield(L, -2, "font");  // insert font table

        lua_pushinteger(L, as_signed(uint32_t(color) & 0xffffffU));  // value
        lua_setfield(L, -2, "color");                                // insert
        // results in {font={name="fontname", size=0}, color=0x0}
    } else if (strcmp(mode, "selection") == 0) {
        auto sel = controlWithWindow(L)->getWindow()->getXournal()->getSelection();
        if (!sel) {
            return luaL_error(L, "There is no selection! ");
        }
        auto rect = sel->getRect();

        lua_pushnumber(L, sel->getRotation());
        lua_setfield(L, -2, "rotation");

        lua_newtable(L);  // create originalBounds table
        pushRectangleHelper(L, sel->getOriginalBounds());
        lua_setfield(L, -2, "originalBounds");  // add originalBounds table to return table

        lua_newtable(L);  // create snappedBounds table
        pushRectangleHelper(L, sel->getSnappedBounds());
        lua_setfield(L, -2, "snappedBounds");  // add snappedBounds table to return table

        lua_newtable(L);  // create boundingBox table
        pushRectangleHelper(L, rect);
        lua_setfield(L, -2, "boundingBox");  // add boundingBox table to return table
    }
    return 1;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::actionsFunctions[] = {
        {"getActionState", applib_getActionState, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"changeActionState", applib_changeActionState, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"activateAction", applib_activateAction, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"changeToolColor", applib_changeToolColor, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"getColorPalette", applib_getColorPalette, xoj::plugin::Permission::NONE,
         xoj::plugin::api::ApiReg::InEdit::YES, xoj::plugin::api::IN_DRAW},
        {"getToolInfo", applib_getToolInfo, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {nullptr, nullptr}};

#endif
