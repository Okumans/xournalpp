/*
 * Xournal++
 *
 * Lua API, application library
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */
#pragma once

#include <cmath>
#include <cstring>
#include <exception>  // for exception
#include <limits>     // for numeric_limits
#include <memory>
#include <shared_mutex>
#include <sstream>
#include <unordered_set>

#include <gtk/gtk.h>
#include <pango/pango.h>
#include <pango/pangocairo.h>
#include <stdint.h>

#include "control/Control.h"
#include "control/ExportHelper.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/Tool.h"
#include "control/ToolEnums.h"               // for ToolSize, ToolType
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/actions/ActionProperties.h"
#include "control/jobs/ExportParameters.h"
#include "control/layer/LayerController.h"
#include "control/pagetype/PageTypeHandler.h"
#include "control/settings/Settings.h"
#include "control/tools/EditSelection.h"
#include "control/tools/ImageHandler.h"
#include "control/zoom/ZoomControl.h"
#include "enums/Action.enum.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "gui/dialog/XojOpenDlg.h"  // for XojO...
#include "gui/dialog/XojSaveDlg.h"  // for XojS...
#include "gui/sidebar/Sidebar.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"  // for Palette
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/SplineSegment.h"
#include "model/Stroke.h"
#include "model/StrokeStyle.h"
#include "model/Text.h"
#include "model/XojPage.h"  // IWYU pragma: keep for XojPage
#include "plugin/LayerElementsWithSelection.h"
#include "plugin/Plugin.h"
#include "plugin/PluginShortcut.h"
#include "undo/InsertUndoAction.h"
#include "undo/PageBackgroundChangedUndoAction.h"
#include "util/GVariantTemplate.h"    // for makeGVariant
#include "util/PathUtil.h"            // for clea...
#include "util/PopupWindowWrapper.h"  // for PopupWindowWrapper
#include "util/ShippedFonts.h"        // for fontMap
#include "util/StringUtils.h"
#include "util/XojMsgBox.h"
#include "util/i18n.h"              // for _
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr (font validation)
#include "util/raii/GVariantSPtr.h"
#include "util/safe_casts.h"  // for round_cast, as_signed, as_unsigned

extern "C" {
#include <lauxlib.h>  // for luaL_Reg, luaL_newstate, luaL_requiref
#include <lua.h>      // for lua_getglobal, lua_getfield, lua_setf...
#include <lualib.h>   // for luaL_openlibs

#include "undo/PageSizeChangeUndoAction.h"
}

#include "plugin/api/Common.h"

#include "plugin/api/Actions.h"
#include "plugin/api/Dialogs.h"
#include "plugin/api/Elements.h"
#include "plugin/api/Files.h"
#include "plugin/api/Fonts.h"
#include "plugin/api/Pages.h"
#include "plugin/api/Ui.h"
#include "plugin/api/View.h"

static const luaL_Reg applib[] = {{"openDialog", applib_openDialog},
                                  {"getActionState", applib_getActionState},
                                  {"changeActionState", applib_changeActionState},
                                  {"activateAction", applib_activateAction},
                                  {"getPageLabel", applib_getPageLabel},
                                  {"glib_rename", applib_glib_rename},
                                  {"fileDialogSave", applib_fileDialogSave},
                                  {"registerUi", applib_registerUi},
                                  {"changeToolColor", applib_changeToolColor},
                                  {"getColorPalette", applib_getColorPalette},
                                  {"changeCurrentPageBackground", applib_changeCurrentPageBackground},
                                  {"changeBackgroundPdfPageNr", applib_changeBackgroundPdfPageNr},
                                  {"getToolInfo", applib_getToolInfo},
                                  {"getFolder", applib_getFolder},
                                  {"getDocumentStructure", applib_getDocumentStructure},
                                  {"scrollToPage", applib_scrollToPage},
                                  {"scrollToPos", applib_scrollToPos},
                                  {"getScrollPos", applib_getScrollPos},
                                  {"setCurrentPage", applib_setCurrentPage},
                                  {"deletePages", applib_deletePages},
                                  {"setPageSize", applib_setPageSize},
                                  {"setCurrentLayer", applib_setCurrentLayer},
                                  {"setLayerVisibility", applib_setLayerVisibility},
                                  {"setCurrentLayerName", applib_setCurrentLayerName},
                                  {"setBackgroundName", applib_setBackgroundName},
                                  {"getDisplayDpi", applib_getDisplayDpi},
                                  {"getZoom", applib_getZoom},
                                  {"setZoom", applib_setZoom},
                                  {"export", applib_export},
                                  {"addStrokes", applib_addStrokes},
                                  {"addSplines", applib_addSplines},
                                  {"addImages", applib_addImages},
                                  {"addTexts", applib_addTexts},
                                  {"addLinks", applib_addLinks},
                                  {"addToSelection", applib_addToSelection},
                                  {"clearSelection", applib_clearSelection},
                                  {"fileDialogOpen", applib_fileDialogOpen},
                                  {"refreshPage", applib_refreshPage},
                                  {"getStrokes", applib_getStrokes},
                                  {"getElementCount", applib_getElementCount},
                                  {"getImages", applib_getImages},
                                  {"getTexts", applib_getTexts},
                                  {"getLinks", applib_getLinks},
                                  {"openFile", applib_openFile},
                                  {"registerPlaceholder", applib_registerPlaceholder},
                                  {"setPlaceholderValue", applib_setPlaceholderValue},
                                  {"getFonts", applib_getFonts},
                                  {"getFont", applib_getFont},
                                  {"setFont", applib_setFont},
                                  // Placeholder
                                  // {"MSG_BT_OK", nullptr},
                                  {nullptr, nullptr}};

/**
 * Open application Library
 */
inline int luaopen_app(lua_State* L) {
    lua_createtable(L, 0, static_cast<int>(std::size(applib) - 1));
    for (const luaL_Reg* entry = applib; entry->name; ++entry) {
        pushGuarded(L, entry->func);
        lua_setfield(L, -2, entry->name);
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
