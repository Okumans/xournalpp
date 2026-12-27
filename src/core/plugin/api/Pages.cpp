/*
 * Xournal++
 *
 * Lua API, application library: pages, layers and backgrounds
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>

#include <stdint.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/layer/LayerController.h"
#include "control/pagetype/PageTypeHandler.h"
#include "model/Document.h"
#include "model/XojPage.h"  // IWYU pragma: keep for XojPage
#include "plugin/Plugin.h"
#include "undo/PageBackgroundChangedUndoAction.h"
#include "undo/PageSizeChangeUndoAction.h"
#include "util/safe_casts.h"  // for round_cast, as_signed, as_unsigned

#include "Common.h"
#include "Tables.h"

/**
 * Change page background of current page
 *
 * @param background string backgroundType (e.g. "graph")
 *
 * Example: app.changeCurrentPageBackground("graph")
 * changes the page background of the current page to graph paper
 */
static int applib_changeCurrentPageBackground(lua_State* L) {
    PageType pt;
    pt.format = PageTypeHandler::getPageTypeFormatForString(luaL_checkstring(L, 1));
    pt.config = luaL_optstring(L, 2, "");

    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* ctrl = plugin->getControl();
    PageBackgroundChangeController* pageBgCtrl = ctrl->getPageBackgroundChangeController();
    pageBgCtrl->changeCurrentPageBackground(pt);

    return 0;
}

/**
 * Select Background Pdf Page for Current Page
 * First argument is an integer (page number) and the second argument is a boolean (isRelative)
 * specifying whether the page number is relative to the current pdf page or absolute
 *
 * @param pageNr integer page-nunmber
 * @param relative boolean should `pageNr` be interpreted relative?
 *
 * Example 1: app.changeBackgroundPdfPageNr(1, true)
 * changes the pdf page to the next one (relative mode)
 *
 * Example 2: app.changeBackgroundPdfPageNr(7, false)
 * changes the page background to the 7th pdf page (absolute mode)
 */
static int applib_changeBackgroundPdfPageNr(lua_State* L) {
    size_t nr = as_unsigned(luaL_checkinteger(L, 1));
    bool relative = true;
    if (lua_isboolean(L, 2)) {
        relative = lua_toboolean(L, 2);
    }

    Control* control = controlWithWindow(L);
    Document* doc = control->getDocument();
    PageRef const page = control->getCurrentPage();

    if (!page) {
        return luaL_error(L, "No page!");
    }

    size_t selected = nr - 1;
    if (relative) {
        bool isPdf = page->getBackgroundType().isPdfPage();
        if (isPdf) {
            selected = page->getPdfPageNr() + nr;
        } else {
            return luaL_error(L, "Current page has no pdf background, cannot use relative mode!");
        }
    }
    if (selected >= doc->getPdfPageCount()) {
        return luaL_error(L, "Pdf page number %d does not exist!", static_cast<int>(selected + 1));
    }

    const PageType oldType = page->getBackgroundType();
    const size_t oldPdfPage = page->getPdfPageNr();
    if (oldType.isPdfPage() && oldPdfPage == selected) {
        return 0;
    }
    auto undo = std::make_unique<PageBackgroundChangedUndoAction>(page, oldType, oldPdfPage, page->getBackgroundImage(),
                                                                  page->getWidth(), page->getHeight());
    bool sizeChanged = false;
    size_t pageNr = npos;
    {
        std::lock_guard lock(*doc);

        // no need to set a type, if we set the page number the type is also set
        page->setBackgroundPdfPageNr(selected);

        XojPdfPageSPtr p = doc->getPdfPage(selected);
        if (p && (p->getWidth() != page->getWidth() || p->getHeight() != page->getHeight())) {
            page->setSize(p->getWidth(), p->getHeight());
            sizeChanged = true;
        }
        pageNr = doc->indexOf(page);
    }
    control->getUndoRedoHandler()->addUndoAction(std::move(undo));
    if (sizeChanged) {
        control->firePageSizeChanged(pageNr);
    } else {
        control->firePageChanged(pageNr);
    }
    control->updateBackgroundSizeButton();

    return 0;
}

/**
 * Returns a table encoding the document structure in a Lua table.
 *
 * @return {pages:{pageWidth:number, pageHeight:number, isAnnotated:boolean, pageTypeFormat:string,
 * pageTypeConfig:string, backgroundColor:integer, pdfBackgroundPageNo:integer, layers:{isVisible:boolean,
 * isAnnotated:boolean}[], currentLayer:integer}[], currentPage:integer, pdfBackgroundFilename:string,
 * xoppFilename:string}
 *
 * The shape of the returned Lua table will be:
 * {
 *   "pages" = {
 *     {
 *       "pageWidth" = number,
 *       "pageHeight" = number,
 *       "isAnnotated" = bool,
 *       "pageTypeFormat" = string,
 *       "pageTypeConfig" = string,
 *       "backgroundColor" = integer,
 *       "pdfBackgroundPageNo" = integer (0, if there is no pdf background page),
 *       "layers" = {
 *         [0] = {
 *           "isVisible" = bool
 *         },
 *         [1] = {
 *           "isVisible" = bool,
 *           "isAnnotated" = bool
 *         },
 *         ...
 *       },
 *       "currentLayer" = integer
 *     },
 *     ...
 *   }
 *   "currentPage" = integer,
 *   "pdfBackgroundFilename" = string (empty if there is none)
 *   "xoppFilename" = string (empty if there is none)
 * }
 *
 * Example: local docStructure = app.getDocumentStructure()
 */
static int applib_getDocumentStructure(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    Document* doc = control->getDocument();

    lua_newtable(L);

    lua_pushliteral(L, "pages");
    lua_newtable(L);  // beginning of pages table

    // stack now has following:
    //   -2 = table to be returned
    //   -1 = pages table/array

    // add pages
    for (size_t p = 1; p <= doc->getPageCount(); ++p) {
        auto page = doc->getPage(p - 1);
        lua_pushinteger(L, as_signed(p));  // key of the page
        lua_newtable(L);                   // beginning of table for page p

        lua_pushnumber(L, page->getWidth());  // value
        lua_setfield(L, -2, "pageWidth");     // insert

        lua_pushnumber(L, page->getHeight());  // value
        lua_setfield(L, -2, "pageHeight");     // insert

        lua_pushboolean(L, page->isAnnotated());  // value
        lua_setfield(L, -2, "isAnnotated");       // insert

        PageType pt = page->getBackgroundType();
        std::string pageTypeFormat = PageTypeHandler::getStringForPageTypeFormat(pt.format);
        lua_pushstring(L, pageTypeFormat.c_str());  // value
        lua_setfield(L, -2, "pageTypeFormat");      // insert

        lua_pushstring(L, pt.config.c_str());   // value
        lua_setfield(L, -2, "pageTypeConfig");  // insert

        lua_pushinteger(L, as_signed(uint32_t(page->getBackgroundColor()) & 0xffffffU));  // value
        lua_setfield(L, -2, "backgroundColor");                                           // insert

        lua_pushinteger(L, as_signed(page->getPdfPageNr()) + 1);  // value
        lua_setfield(L, -2, "pdfBackgroundPageNo");               // insert

        lua_newtable(L);  // beginning of layers table

        // add background layer
        lua_pushinteger(L, 0);  // key of the layer
        lua_newtable(L);        // beginning of table for background layer

        lua_pushboolean(L, page->isLayerVisible(0U));  // value
        lua_setfield(L, -2, "isVisible");              // insert

        lua_pushstring(L, page->getBackgroundName().c_str());  // value
        lua_setfield(L, -2, "name");                           // insert

        lua_settable(L, -3);  // end of table for background layer

        // add (non-background) layers
        int currLayer = 0;

        for (auto l: page->getLayers()) {
            lua_pushinteger(L, ++currLayer);  // key of the layer
            lua_newtable(L);                  // beginning of table for layer l

            lua_pushstring(L, l->getName().c_str());  // value
            lua_setfield(L, -2, "name");              // insert

            lua_pushboolean(L, l->isVisible());  // value
            lua_setfield(L, -2, "isVisible");    // insert

            lua_pushboolean(L, l->isAnnotated());  // value
            lua_setfield(L, -2, "isAnnotated");    // insert

            lua_settable(L, -3);  // end of table for layer l
        }
        lua_setfield(L, -2, "layers");  // end of layers table

        lua_pushinteger(L, as_signed(page->getSelectedLayerId()));  // value
        lua_setfield(L, -2, "currentLayer");                        // insert

        lua_settable(L, -3);  // end of table for page p
    }
    lua_settable(L, -3);  // end of pages table

    lua_pushinteger(L, as_signed(control->getCurrentPageNo()) + 1);  // value
    lua_setfield(L, -2, "currentPage");                              // insert

    lua_pushstring(L, doc->getPdfFilepath().string().c_str());  // value
    lua_setfield(L, -2, "pdfBackgroundFilename");               // insert

    lua_pushstring(L, doc->getFilepath().string().c_str());  // value
    lua_setfield(L, -2, "xoppFilename");                     // insert

    return 1;
}

/**
 * Obtains the label of the specified page in the pdf background.
 *
 * @param page integer
 * @return string|nil Returns the label on success and (nil, message) if page number is out of range.
 * @return string
 *
 * Example 1: local label = app.getPageLabel(10)
 ' obtains the page label of page 10 in the background pdf
 **/
static int applib_getPageLabel(lua_State* L) {
    const Plugin* plugin = Plugin::getPluginFromLua(L);
    const Control* control = plugin->getControl();
    const XojPdfDocument& doc = control->getDocument()->getPdfDocument();

    const lua_Integer number = luaL_checkinteger(L, 1);
    const size_t pagenr = static_cast<size_t>(number) - 1;

    // lua_pushfstring has its own formats: %I is a lua_Integer, there is none for size_t
    if (pagenr >= doc.getPageCount()) {
        lua_pushnil(L);
        lua_pushfstring(L, "page nr %I is out of range", number);
        return 2;
    }

    auto pdfPage = doc.getPage(pagenr);
    if (!pdfPage) {
        lua_pushnil(L);
        lua_pushfstring(L, "page nr %I is out of range", number);
        return 2;
    }
    std::string label = pdfPage->getPageLabel();
    lua_pushlstring(L, label.c_str(), label.length());
    return 1;
}

/**
 * Sets the current page as indicated (without scrolling)
 * The page number passed is clamped to the range between first page and last page
 *
 * @param pageNr integer (automatically clamped)
 *
 * Example: app.setCurrentPage(1)
 * makes the first page the new current page
 **/
static int applib_setCurrentPage(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    size_t pageId = as_unsigned(luaL_checkinteger(L, 1));
    const size_t first = 1;
    const size_t last = control->getDocument()->getPageCount();
    if (last == 0) {
        return 0;
    }
    control->firePageSelected(std::clamp(pageId, first, last) - 1);

    return 0;
}

/**
 * Deletes the pages with these numbers, whatever is selected in the sidebar, as one undo step. The action
 * "delete-page" deletes the selected pages instead. The current page stays current if it is not deleted.
 *
 * @param pageNrs integer[] the numbers of the pages, the first page being number 1
 *
 * Example: app.deletePages({2, 3})
 **/
static int applib_deletePages(lua_State* L) {
    Control* control = controlWithWindow(L);
    luaL_checktype(L, 1, LUA_TTABLE);

    const size_t pageCount = control->getDocument()->getPageCount();
    const size_t entries = lua_rawlen(L, 1);
    // Check all first: a Lua error must not skip the destructor of the list of pages
    for (size_t i = 1; i <= entries; i++) {
        lua_rawgeti(L, 1, as_signed(i));
        int isInteger = 0;
        const lua_Integer number = lua_tointegerx(L, -1, &isInteger);
        lua_pop(L, 1);
        if (!isInteger) {
            return luaL_error(L, "Entry %d is not a page number", static_cast<int>(i));
        }
        if (number < 1 || as_unsigned(number) > pageCount) {
            return luaL_error(L, "page nr %I is out of range", number);
        }
    }

    bool deleted = false;
    {
        std::vector<size_t> pages;
        pages.reserve(entries);
        for (size_t i = 1; i <= entries; i++) {
            lua_rawgeti(L, 1, as_signed(i));
            pages.push_back(static_cast<size_t>(lua_tointeger(L, -1)) - 1);
            lua_pop(L, 1);
        }
        deleted = control->deletePages(std::move(pages));
    }
    if (!deleted) {
        return luaL_error(L, "A document keeps at least one page: not all of them can be deleted");
    }
    return 0;
}

/**
 * Sets the width and height of the current page in pt = 1/72 inch either relatively or absolutely (by default)
 *
 * @param width number
 * @param height number
 * @param relative boolean
 *
 * Example 1: app.setPageSize(595.275591, 841.889764)
 * makes the current page have standard (A4 paper) width and height (absolute mode)
 *
 * Example 2: app.setPageSize(0, 14.17*6, true)
 * adds 14.17*6 pt = 3cm to the height of the page (relative mode)
 **/
static int applib_setPageSize(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    Document* doc = control->getDocument();
    PageRef const& page = control->getCurrentPage();

    if (!page) {
        return luaL_error(L, "No page!");
    }

    double width = checkFinite(L, 1, "The width");
    double height = checkFinite(L, 2, "The height");

    bool relative = false;
    if (lua_isboolean(L, 3)) {
        relative = lua_toboolean(L, 3);
    }

    if (relative) {
        width += page->getWidth();
        height += page->getHeight();
    }

    if (width > 0 && height > 0) {
        doc->lock();
        double oldW = page->getWidth();
        double oldH = page->getHeight();
        Document::setPageSize(page, width, height);
        doc->unlock();
        control->getUndoRedoHandler()->addUndoAction(std::make_unique<PageSizeChangeUndoAction>(page, oldW, oldH));
    }

    size_t pageNo = doc->indexOf(page);
    if (pageNo != npos && pageNo < doc->getPageCount()) {
        control->firePageSizeChanged(pageNo);
    }

    return 0;
}

/**
 * Sets the current layer of the current page as indicated and updates visibility if specified (by default it does not)
 * Displays an error message, if the selected layer does not exist
 *
 * @param layerNr integer number of the (non-background) layer
 * @param change_visibility boolean true -> makes all layers up to the selected one visible, all others invisible
 *
 * Example 1: app.setCurrentLayer(2, true)
 * makes the second (non-background) layer the current layer and makes layers 1, 2 and the background layer visible, the
 *others hidden
 *
 * Example 2: app.setCurrentLayer(2, false)
 * makes the second (non-background) layer the current layer and does not change visibility
 **/
static int applib_setCurrentLayer(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    PageRef const& page = control->getCurrentPage();

    if (!page) {
        return luaL_error(L, "No page!");
    }

    size_t layerCount = page->getLayerCount();
    const lua_Integer layerId = luaL_checkinteger(L, 1);

    if (layerId < 0 || as_unsigned(layerId) > layerCount) {
        return luaL_error(L, "No layer with layer ID %I", layerId);
    }

    bool update = false;
    if (lua_isboolean(L, 2)) {
        update = lua_toboolean(L, 2);
    }

    control->getLayerController()->switchToLay(as_unsigned(layerId), update);

    return 0;
}

/**
 * Sets the visibility of the current layer
 *
 * @param visible boolean
 *
 * Example: app.setLayerVisibility(true)
 * makes the current layer visible
 */
static int applib_setLayerVisibility(lua_State* L) {
    Control* control = controlWithWindow(L);

    bool enabled = true;
    if (lua_isboolean(L, 1)) {
        enabled = lua_toboolean(L, 1);
    }

    auto layerId = control->getCurrentPage()->getSelectedLayerId();
    control->getLayerController()->setLayerVisible(layerId, enabled);
    return 0;
}

/**
 * Sets currently selected layer's name.
 *
 * @param name string
 *
 * Example: app.setCurrentLayerName("Custom name 1")
 * Changes current layer name to "Custom name 1"
 **/
static int applib_setCurrentLayerName(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();

    if (lua_isstring(L, 1)) {
        auto name = lua_tostring(L, 1);
        LayerController* layers = control->getLayerController();
        layers->renameLayer(layers->getCurrentLayerId(), name);
    }

    return 0;
}

/**
 * Sets background name.
 *
 * @param name string
 *
 * Example: app.setBackgroundName("Custom name 1")
 * Changes background name to "Custom name 1"
 **/
static int applib_setBackgroundName(lua_State* L) {
    Control* control = controlWithWindow(L);
    PageRef const page = control->getCurrentPage();

    if (!page) {
        return luaL_error(L, "No page!");
    }

    if (lua_isstring(L, 1)) {
        control->getLayerController()->renameLayer(0, lua_tostring(L, 1));
    }

    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::pagesFunctions[] = {
        {"getPageLabel", applib_getPageLabel},
        {"changeCurrentPageBackground", applib_changeCurrentPageBackground, xoj::plugin::Permission::EDIT},
        {"changeBackgroundPdfPageNr", applib_changeBackgroundPdfPageNr, xoj::plugin::Permission::EDIT},
        {"getDocumentStructure", applib_getDocumentStructure},
        {"setCurrentPage", applib_setCurrentPage},
        {"deletePages", applib_deletePages, xoj::plugin::Permission::EDIT},
        {"setPageSize", applib_setPageSize, xoj::plugin::Permission::EDIT},
        {"setCurrentLayer", applib_setCurrentLayer, xoj::plugin::Permission::EDIT},
        {"setLayerVisibility", applib_setLayerVisibility, xoj::plugin::Permission::EDIT},
        {"setCurrentLayerName", applib_setCurrentLayerName, xoj::plugin::Permission::EDIT},
        {"setBackgroundName", applib_setBackgroundName, xoj::plugin::Permission::EDIT},
        {nullptr, nullptr}};

#endif
