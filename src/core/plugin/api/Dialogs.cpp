/*
 * Xournal++
 *
 * Lua API, application library: dialogs
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/MainWindow.h"
#include "gui/dialog/XojOpenDlg.h"  // for xoj::OpenDlg
#include "gui/dialog/XojSaveDlg.h"  // for xoj::SaveExportDialog
#include "plugin/Plugin.h"
#include "util/PopupWindowWrapper.h"  // for PopupWindowWrapper
#include "util/XojMsgBox.h"
#include "util/i18n.h"  // for _

#include "Common.h"
#include "Tables.h"

/**
 * Create a 'Save As' dialog and once the user has chosen the filepath of the location to save
 * calls the specified callback function to which it passes the filepath or the empty string, if the
 * operation was cancelled.
 *
 * @param cb string name of the callback function(path:string) to call when a file has been chosen
 * @param filename string suggestion for a filename, defaults to "Untitled"
 *
 * Examples:
 *   app.fileDialogSave("cb") -- defaults to suggestion "Untitled" in current working directory
 *   app.fileDialogSave("cb", "foo") -- suggests "foo" as filename in current working directory
 *   app.fileDialogSave("cb", "/path/to/folder/bar.png") -- suggestes the given absolute path
 */
static int applib_fileDialogSave(lua_State* L) {

    lua_settop(L, 2);  // discard extra arguments
    const char* luaCallback = luaL_checkstring(L, 1);
    const char* suggestion = luaL_optstring(L, 2, _("Untitled"));
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* ctrl = controlWithWindow(L);

    // After the checks: a Lua error would skip the destructors
    fs::path suggestedPath{suggestion};
    if (!suggestedPath.has_parent_path()) {
        suggestedPath = "." / suggestedPath;
    }

    const PluginCall answerKind =
            xoj::plugin::PluginCallScope::isUserCallActive(ctrl) ? PluginCall::ANSWER : PluginCall::CALLBACK_ANSWER;
    auto callback =
            plugin->bind([plugin, luaCallback = std::string(luaCallback), answerKind](std::optional<fs::path> p) {
                plugin->call(luaCallback, p ? p->string() : std::string(), answerKind);
            });

    auto popup = xoj::popup::PopupWindowWrapper<xoj::SaveExportDialog>(ctrl->getSettings(), std::move(suggestedPath),
                                                                       _("Save File"), _("Save"), std::move(callback));
    popup.showNative(GTK_WINDOW(ctrl->getWindow()->getWindow()));

    return 0;
}


/**
 * Create an 'Open File' dialog and when the user has chosen a filepath
 * call a callback function whose sole argument is the filepath.
 *
 * @param cb string name of the callback function(path:string) to call when a file was chosen
 * @param types string[] array of the different allowed extensions e.g. {'\*.bmp', '\*.png'}
 *
 * Examples:
 *   app.fileDialogOpen("cb", {})
 *   app.fileDialogOpen("cb", {'*.bmp', '*.png'})
 */
static int applib_fileDialogOpen(lua_State* L) {

    // discard any extra arguments passed in
    lua_settop(L, 2);
    const char* callback = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);

    // Get vector of supported formats from Lua stack
    lua_pushnil(L);
    while (lua_next(L, 2)) {
        // Checked before anything is allocated: a Lua error would skip the destructors
        if (lua_type(L, -1) != LUA_TSTRING) {
            return luaL_error(L, "The file types must be strings");
        }
        lua_pop(L, 1);
    }
    std::vector<std::string> formats;
    // stack now contains: -1 => table
    lua_pushnil(L);
    // stack now contains: -1 => nil; 2 => table, 1 => string
    while (lua_next(L, 2)) {
        // stack now contains: -1 => value; -2 => key; 2 => table, 1 => string
        const char* value = lua_tostring(L, -1);
        formats.push_back(value);
        lua_pop(L, 1);
        // stack now contains: -1 => key; 2 => table, 1 => string
    }
    lua_pop(L, 1);  // Stack is now the same as it was on entry to this function

    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* ctrl = plugin->getControl();

    const PluginCall answerKind =
            xoj::plugin::PluginCallScope::isUserCallActive(ctrl) ? PluginCall::ANSWER : PluginCall::CALLBACK_ANSWER;
    xoj::OpenDlg::showMultiFormatDialog(
            ctrl->getGtkWindow(), formats,
            plugin->bind([plugin, callback = std::string(callback), answerKind](fs::path path) {
                g_message("%s", (_F("file: {1}") % path.string()).c_str());
                plugin->call(callback, path.string(), answerKind);
            }));
    return 0;
}


/**
 * Open a dialog with arbitrary text and buttons (with callbacks)
 *
 * @param message string
 * @param options table<integer, string> integer to button texts
 * @param cb string name of the callback function(button:integer) to call on user interaction
 * @param error boolean is this message an error (optional)
 *
 * Example 1: app.openDialog("Test123", {[1] = "Yes", [2] = "No"}, "cb", false)
 *   or       app.openDialog("Test123", {"Yes", "No"}, "cb")
 * Pops up a message box with two buttons "Yes" and "No" and executed function "cb" whose single parameter is the number
 * corresponding to the button the user clicked.
 *
 * If the optional boolean parameter is true, the dialog is treated as an error message
 * Example 2: app.openDialog("Invalid parameter", {"Ok"}, "", true)
 *
 * Warning: the callback function is never called if the dialog is closed without pressing one of the custom buttons.
 */
static int applib_openDialog(lua_State* L) {
    const char* msg = luaL_checkstring(L, 1);

    // discard any extra arguments passed in
    lua_settop(L, 4);
    luaL_checktype(L, 2, LUA_TTABLE);

    // Checked before anything is allocated: a Lua error would skip the destructors
    lua_pushnil(L);  // initial key for table traversal with `next`
    while (lua_next(L, 2) != 0) {
        luaL_checkstring(L, -1);
        lua_pop(L, 1);
    }
    const char* callback = luaL_optstring(L, 3, "");

    lua_pushnil(L);
    std::vector<XojMsgBox::Button> buttons;

    while (lua_next(L, 2) != 0) {
        int index = static_cast<int>(lua_tointeger(L, -2));
        buttons.emplace_back(lua_tostring(L, -1), index);
        lua_pop(L, 1);
    }

    std::string cb = callback;
    bool error = lua_toboolean(L, 4);

    Plugin* plugin = Plugin::getPluginFromLua(L);

    const std::string& pluginName = plugin->getName();
    auto header = (error ? std::string("<b>Error in </b>") : "") + std::string("Xournal++ Plugin «") + pluginName + "»";

    const PluginCall answerKind = xoj::plugin::PluginCallScope::isUserCallActive(plugin->getControl()) ?
                                          PluginCall::ANSWER :
                                          PluginCall::CALLBACK_ANSWER;
    auto answer = [cb, plugin, answerKind](int response) {
        if (cb != "" && response >= 1) {
            plugin->call(cb, static_cast<ptrdiff_t>(response), answerKind);
        }
    };
    plugin->closeWithPlugin(
            XojMsgBox::askQuestionWithMarkup(nullptr, header, msg, buttons, plugin->bind(std::move(answer))));

    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::dialogsFunctions[] = {
        {"openDialog", applib_openDialog, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_DRAWING},
        {"fileDialogSave", applib_fileDialogSave, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_DRAWING},
        {"fileDialogOpen", applib_fileDialogOpen, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_DRAWING},
        {nullptr, nullptr}};

#endif
