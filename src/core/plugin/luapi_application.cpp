/*
 * Xournal++
 *
 * Lua API, application library: puts it together
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#include "luapi_application.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <array>    // for array
#include <string>   // for string
#include <utility>  // for index_sequence

#include "api/Common.h"  // for pushGuarded
#include "api/Tables.h"
#include "control/ToolEnums.h"            // for ToolType, ToolSize, EraserType
#include "control/tools/EditSelection.h"  // for EditSelection
#include "model/TextAlignment.h"          // for TextAlignment
#include "util/i18n.h"                    // for _F, FS

#include "LuaJson.h"  // for openJsonMarks

namespace {

/// A function which other versions of Xournal++ have: scripts written for those get told what to do
struct MissingFunction {
    const char* name;
    const char* instead;  ///< nullptr if there is nothing
    bool answersLater;    ///< what replaces it does not return the answer
};

constexpr std::array MISSING_FUNCTIONS{
        MissingFunction{"getFilePath", "app.fileDialogOpen()", true},
        MissingFunction{"saveAs", "app.fileDialogSave()", true},
        MissingFunction{"msgbox", "app.openDialog()", true},
        MissingFunction{"uiAction", "app.activateAction() or app.changeActionState()", false},
        MissingFunction{"sidebarAction", "app.activateAction()", false},
        MissingFunction{"layerAction", "app.activateAction()", false},
        MissingFunction{"getSidebarPageNo", nullptr, false},
        MissingFunction{"setSidebarPageNo", nullptr, false},
        MissingFunction{"showFloatingToolbox", nullptr, false},
};

template <size_t I>
int applib_missing(lua_State* L) {
    constexpr const MissingFunction& missing = MISSING_FUNCTIONS[I];
    luaL_where(L, 1);
    {  // lua_error() skips destructors
        std::string message;
        if (missing.instead == nullptr) {
            message =
                    FS(_F("app.{1}() is not available in this version of Xournal++. There is nothing to use instead.") %
                       missing.name);
        } else if (missing.answersLater) {
            message = FS(_F("app.{1}() is not available in this version of Xournal++. Use {2} instead: it gives the "
                            "answer to a callback function and does not return it.") %
                         missing.name % missing.instead);
        } else {
            message = FS(_F("app.{1}() is not available in this version of Xournal++. Use {2} instead.") %
                         missing.name % missing.instead);
        }
        lua_pushlstring(L, message.data(), message.size());
    }
    lua_concat(L, 2);
    return lua_error(L);
}

/// Adds the functions of `functions` to the table on top of the stack
void addFunctions(lua_State* L, const char* prefix, const xoj::plugin::api::ApiReg* functions) {
    for (const xoj::plugin::api::ApiReg* entry = functions; entry->name; ++entry) {
        const std::string qualified = std::string(prefix) + entry->name + "()";
        pushGuarded(L, entry->func, entry->permission, qualified.c_str(), static_cast<int>(entry->inEdit),
                    static_cast<int>(entry->inDraw));
        lua_setfield(L, -2, entry->name);
    }
}

/// Makes the metatable of a handle, which gives it the methods
void addHandleMethods(lua_State* L, const char* metatable, const char* prefix,
                      const xoj::plugin::api::ApiReg* methods) {
    luaL_newmetatable(L, metatable);
    lua_newtable(L);
    addFunctions(L, prefix, methods);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);
}

/// Adds the MISSING_FUNCTIONS to the table on top of the stack
template <size_t... I>
void addMissingFunctions(lua_State* L, std::index_sequence<I...>) {
    ((pushGuarded(L, applib_missing<I>), lua_setfield(L, -2, MISSING_FUNCTIONS[I].name)), ...);
}

}  // namespace

/**
 * Open application Library
 */
int luaopen_app(lua_State* L) {
    lua_newtable(L);
    for (const xoj::plugin::api::ApiReg* table:
         {xoj::plugin::api::actionsFunctions, xoj::plugin::api::dialogsFunctions, xoj::plugin::api::elementsFunctions,
          xoj::plugin::api::filesFunctions, xoj::plugin::api::fontsFunctions, xoj::plugin::api::pagesFunctions,
          xoj::plugin::api::uiFunctions, xoj::plugin::api::viewFunctions}) {
        addFunctions(L, "app.", table);
    }

    addMissingFunctions(L, std::make_index_sequence<MISSING_FUNCTIONS.size()>{});

    lua_newtable(L);  // table of constants
    // ToolType enum
    for (unsigned int i = 0; i < TOOL_END_ENTRY; i++) {
        auto toolType = static_cast<ToolType>(i);
        std::string s = toolTypeToString(toolType).data();
        std::string key = "Tool_" + s;
        lua_pushinteger(L, i);  // value
        lua_setfield(L, -2, key.c_str());
    }
    // ToolSize enum
    for (unsigned int i = 0; i <= TOOL_SIZE_NONE; i++) {
        auto toolSize = static_cast<ToolSize>(i);
        std::string s = toolSizeToString(toolSize).data();
        std::string key = "ToolSize_" + s;
        lua_pushinteger(L, i);  // value
        lua_setfield(L, -2, key.c_str());
    }
    // EraserType enum
    for (unsigned int i = 0; i <= ERASER_TYPE_DELETE_STROKE; i++) {
        auto eraserType = static_cast<EraserType>(i);
        std::string s = eraserTypeToString(eraserType).data();
        std::string key = "EraserType_" + s;
        lua_pushinteger(L, i);  // value
        lua_setfield(L, -2, key.c_str());
    }
    // EditSelection::OrderChange enum (both documented app.C.OrderChange.<name> table and legacy OrderChange_<name>)
    lua_newtable(L);
    for (auto change: EditSelection::allChanges) {
        std::string s = EditSelection::orderChangeToString(change).data();
        lua_pushinteger(L, static_cast<int>(change));
        lua_setfield(L, -2, s.c_str());
    }
    lua_setfield(L, -2, "OrderChange");
    for (auto change: EditSelection::allChanges) {
        std::string s = EditSelection::orderChangeToString(change).data();
        std::string key = "OrderChange_" + s;
        lua_pushinteger(L, static_cast<int>(change));  // value
        lua_setfield(L, -2, key.c_str());
    }


    // TextAlignment enum
    for (auto align: TextAlignment::allAlignments) {
        std::string s = TextAlignment::alignmentToString(align).data();
        std::string key = "Alignment_" + s;
        lua_pushinteger(L, static_cast<int>(align));  // value
        lua_setfield(L, -2, key.c_str());
    }


    lua_setfield(L, -2, "C");

    return 1;
}

int luaopen_xoj(lua_State* L) {
    lua_newtable(L);
    lua_pushinteger(L, xoj::plugin::API_VERSION);
    lua_setfield(L, -2, "apiVersion");

    lua_newtable(L);
    addFunctions(L, "xoj.commands.", xoj::plugin::api::commandsFunctions);
    lua_setfield(L, -2, "commands");

    lua_newtable(L);
    addFunctions(L, "xoj.document.", xoj::plugin::api::documentFunctions);
    addHandleMethods(L, "xoj.Page", "Page:", xoj::plugin::api::pageMethods);
    addHandleMethods(L, "xoj.Layer", "Layer:", xoj::plugin::api::layerMethods);
    addHandleMethods(L, "xoj.Element", "Element:", xoj::plugin::api::elementMethods);
    xoj::plugin::api::openDocumentHandles(L);
    lua_setfield(L, -2, "MIXED");
    xoj::plugin::api::openDocumentFields(L);
    lua_setfield(L, -2, "document");

    xoj::plugin::api::openImages(L);
    addFunctions(L, "xoj.", xoj::plugin::api::imageFunctions);
    addFunctions(L, "xoj.", xoj::plugin::api::textFunctions);

    lua_newtable(L);
    addFunctions(L, "xoj.tools.", xoj::plugin::api::toolsFunctions);
    lua_setfield(L, -2, "tools");

    lua_newtable(L);
    addFunctions(L, "xoj.panels.", xoj::plugin::api::panelsFunctions);
    lua_setfield(L, -2, "panels");
    addHandleMethods(L, xoj::plugin::api::PANEL_METATABLE, "Panel:", xoj::plugin::api::panelMethods);
    xoj::plugin::api::openPanels(L);

    lua_newtable(L);
    addFunctions(L, "xoj.events.", xoj::plugin::api::eventsFunctions);
    lua_setfield(L, -2, "events");

    lua_newtable(L);
    addFunctions(L, "xoj.plugin.", xoj::plugin::api::pluginFunctions);
    lua_setfield(L, -2, "plugin");

    lua_newtable(L);
    addFunctions(L, "xoj.settings.", xoj::plugin::api::settingsFunctions);
    lua_setfield(L, -2, "settings");

    lua_newtable(L);
    addFunctions(L, "xoj.json.", xoj::plugin::api::jsonFunctions);
    xoj::plugin::openJsonMarks(L);
    lua_setfield(L, -2, "NULL");
    lua_setfield(L, -2, "json");

    lua_newtable(L);
    addFunctions(L, "xoj.process.", xoj::plugin::api::processFunctions);
    lua_setfield(L, -2, "process");

    addFunctions(L, "xoj.", xoj::plugin::api::timerFunctions);
    addFunctions(L, "xoj.", xoj::plugin::api::toastFunctions);
    addFunctions(L, "xoj.", xoj::plugin::api::formsFunctions);

    addHandleMethods(L, xoj::plugin::api::COMMAND_METATABLE, "Command:", xoj::plugin::api::commandMethods);
    addHandleMethods(L, xoj::plugin::api::SUBSCRIPTION_METATABLE,
                     "Subscription:", xoj::plugin::api::subscriptionMethods);
    addHandleMethods(L, xoj::plugin::api::TIMER_METATABLE, "Timer:", xoj::plugin::api::timerMethods);
    addHandleMethods(L, xoj::plugin::api::TOOL_METATABLE, "Tool:", xoj::plugin::api::toolMethods);
    addHandleMethods(L, xoj::plugin::api::SETTINGS_GROUP_METATABLE,
                     "SettingsGroup:", xoj::plugin::api::settingsGroupMethods);
    addHandleMethods(L, xoj::plugin::api::PROCESS_METATABLE, "Process:", xoj::plugin::api::processMethods);
    return 1;
}

#endif
