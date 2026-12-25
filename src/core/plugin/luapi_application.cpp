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

#include "api/Common.h"  // for pushGuarded
#include "api/Tables.h"
#include "control/ToolEnums.h"            // for ToolType, ToolSize, EraserType
#include "control/tools/EditSelection.h"  // for EditSelection
#include "model/TextAlignment.h"          // for TextAlignment

/**
 * Open application Library
 */
int luaopen_app(lua_State* L) {
    lua_newtable(L);
    for (const luaL_Reg* table:
         {xoj::plugin::api::actionsFunctions, xoj::plugin::api::dialogsFunctions, xoj::plugin::api::elementsFunctions,
          xoj::plugin::api::filesFunctions, xoj::plugin::api::fontsFunctions, xoj::plugin::api::pagesFunctions,
          xoj::plugin::api::uiFunctions, xoj::plugin::api::viewFunctions}) {
        for (const luaL_Reg* entry = table; entry->name; ++entry) {
            pushGuarded(L, entry->func);
            lua_setfield(L, -2, entry->name);
        }
    }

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

#endif
