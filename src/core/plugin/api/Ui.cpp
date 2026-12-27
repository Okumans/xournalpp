/*
 * Xournal++
 *
 * Lua API, application library: menu entries, buttons and placeholders of the plugin
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <limits>    // for numeric_limits
#include <optional>  // for optional
#include <utility>   // for move

#include "control/commands/CanvasShortcut.h"   // for parseShortcut
#include "control/commands/CommandRegistry.h"  // for CommandSpec
#include "plugin/Plugin.h"
#include "util/safe_casts.h"  // for round_cast, as_signed, as_unsigned

#include "Common.h"
#include "Tables.h"

/**
 * Allow to register menupoints and toolbar buttons. This needs to be called from initUi
 *
 * @param opts {menu: string, callback: string, toolbarID: string, mode:integer, accelerator:string, shortcut:string,
 * parentPath:string}
 *   options (`mode`, `toolbarID`, `accelerator`, `shortcut` and `parentPath` are optional)
 * @return {menuId:integer}
 *
 * Example 1: app.registerUi({["menu"] = "HelloWorld", callback="printMessage", mode=1, accelerator="<Control>a"})
 * registers a menupoint with name "HelloWorld" executing a function named "printMessage", in mode 1,
 * which can be triggered via the "<Control>a" keyboard accelerator
 *
 * Example 2: app.registerUi({callback ="blueDashedPen", toolbarId="CUSTOM_PEN_1", iconName="bluePenIcon"})
 * registers a toolbar icon named "bluePenIcon" executing a function named "blueDashedPen". Its button is at the end of
 * the toolbar. A layout in the toolbar.ini file can give it another place, using the name "Plugin::CUSTOM_PEN_1".
 * The icon can also be an image in the folder of the plugin, with its ending: iconName="bluePenIcon.svg".
 * Note that in toolbar.ini the string "Plugin::" must always be prepended to the toolbarId specified in the plugin
 *
 * Example 3: app.registerUi({menu="Document", callback="newDoc", parentPath="File/New"})
 * registers a menu item "Document" under a submenu "File/New" in the Plugins menu.
 * Use "/" to create nested submenus, e.g., parentPath="File/Export/PDF" creates File > Export > PDF hierarchy.
 *
 * The mode and accelerator are optional. When specifying the mode, the callback function should have one parameter
   that receives the mode. This is useful for callback functions that are shared among multiple menu entries.
 *
 * The optional shortcut is a canvas-scoped key binding. It is dispatched after the active page/input handler gets
 * first chance to consume the key and is suppressed while a text editor is active. Unlike accelerator, it does not
 * install a window-wide GTK accelerator, so it is safe for one-letter tool shortcuts.
 *
 * The parentPath parameter creates submenu hierarchy. Without it, the menu item appears directly in the Plugins menu.
 * With parentPath, the item is placed under a nested submenu path. For example, parentPath="Tools/Custom"
 * creates "Plugins > [plugin name] > Tools > Custom > [menu item]".
 */
static int applib_registerUi(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    if (!plugin->isInInitUi()) {
        return luaL_error(L, "registerUi needs to be called within initUi()");
    }

    // discard any extra arguments passed in
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);

    // Now to get the data out of the table
    // 'unpack' the table by putting the values onto
    // the stack first. Then convert those stack values
    // into an appropriate C type.
    lua_getfield(L, 1, "accelerator");
    lua_getfield(L, 1, "parentPath");
    lua_getfield(L, 1, "menu");
    lua_getfield(L, 1, "callback");
    lua_getfield(L, 1, "mode");
    lua_getfield(L, 1, "toolbarId");
    lua_getfield(L, 1, "iconName");
    lua_getfield(L, 1, "shortcut");
    const char* accelerator = luaL_optstring(L, 2, "");
    const char* parentPath = luaL_optstring(L, 3, "");
    const char* menu = luaL_optstring(L, 4, "");
    const char* callback = luaL_optstring(L, 5, nullptr);
    const ptrdiff_t mode = luaL_optinteger(L, 6, std::numeric_limits<ptrdiff_t>::max());
    const char* toolbarId = luaL_optstring(L, 7, "");
    const char* iconName = luaL_optstring(L, 8, "");
    const char* shortcut = luaL_optstring(L, 9, "");
    if (callback == nullptr) {
        return luaL_error(L, "Missing callback function!");
    }

    if (shortcut[0] != '\0') {
        if (!xoj::commands::parseShortcut(shortcut)) {
            return luaL_error(L, "Invalid canvas shortcut: \"%s\"", shortcut);
        }
    }

    size_t menuId = 0;
    {
        CommandSpec spec;
        spec.label = menu;
        spec.labelHasMnemonic = true;
        spec.menuPath = parentPath;
        spec.icon = iconName;
        spec.toolbarName = toolbarId;
        spec.accelerator = accelerator;
        spec.canvasKey = shortcut;
        constexpr auto NO_MODE = std::numeric_limits<ptrdiff_t>::max();
        menuId = plugin->registerUi(std::move(spec), callback, mode == NO_MODE ? std::nullopt : std::optional(mode));
    }

    // Make sure to remove all vars which are put to the stack before!
    lua_pop(L, 8);

    // Add return value to the Stack
    lua_createtable(L, 0, 2);

    lua_pushstring(L, "menuId");
    lua_pushinteger(L, as_signed(menuId));
    lua_settable(L, -3); /* 3rd element from the stack top */

    return 1;
}

/**
 * Registers a new placeholder label for the toolbar.
 *
 * @param id string: The placeholder ID (must be unique for each placeholder)
 * @param description string: The label description shown in the toolbar
 *
 * Example:
 *   app.registerPlaceholder("vi-mode", "Current mode")
 *
 * The placeholder can then be updated with app.setPlaceholderValue(id, value).
 */
static int applib_registerPlaceholder(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    const char* id = luaL_checkstring(L, 1);
    const char* description = luaL_checkstring(L, 2);
    plugin->registerPlaceholder(id, description);
    return 0;
}


/**
 * Set the value of a plugin placeholder label in the toolbar.
 *
 * @param id string: The placeholder ID
 * @param value string: The value to display
 *
 * Example: app.setPlaceholderValue("vi-mode", "Current mode")
 * Updates the toolbar placeholder with the given value.
 */
static int applib_setPlaceholderValue(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    const char* id = luaL_checkstring(L, 1);
    const char* value = luaL_checkstring(L, 2);
    plugin->setPlaceholderValue(id, value);
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::uiFunctions[] = {{"registerUi", applib_registerUi},
                                                                  {"registerPlaceholder", applib_registerPlaceholder},
                                                                  {"setPlaceholderValue", applib_setPlaceholderValue},
                                                                  {nullptr, nullptr}};

#endif
