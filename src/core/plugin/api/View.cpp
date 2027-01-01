/*
 * Xournal++
 *
 * Lua API, application library: zoom and scrolling
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/events/AppEvents.h"  // for AppEvents
#include "control/zoom/ZoomControl.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/XojPage.h"  // IWYU pragma: keep for XojPage
#include "plugin/Plugin.h"
#include "plugin/PluginPermissions.h"  // for PluginCallScope
#include "util/PathUtil.h"    // for clea...
#include "util/safe_casts.h"  // for round_cast, as_signed, as_unsigned

#include "Common.h"
#include "Tables.h"

/**
 * Notifies program of any updates to the working document caused
 * by the API.
 *
 * Example: app.refreshPage()
 */
static int applib_refreshPage(lua_State* L) {
    Control* ctrl = controlWithWindow(L);
    PageRef const& page = ctrl->getCurrentPage();
    if (page) {
        page->firePageChanged();
        // Also for what the script changed without an undo step
        ctrl->getEvents().noteEdited(page);
    } else {
        return luaL_error(L, "Called applib_refreshPage, but there is no current page.");
    }
    return 0;
}

/**
 * Scrolls to the page specified relatively or absolutely (by default)
 * The page number is clamped to the range between the first and last page.
 * If an action of the user runs the script, the first scroll to another page can be undone with "Back".
 *
 * @param page integer (automatically clamped)
 * @param relative boolean
 *
 * Example 1: app.scrollToPage(1, true)
 * scrolls to the next page (relative mode)
 *
 * Example 2: app.scrollToPage(10)
 * scrolls to page 10 (absolute mode)
 **/
static int applib_scrollToPage(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();

    int val = static_cast<int>(luaL_checkinteger(L, 1));
    bool relative = false;
    if (lua_isboolean(L, 2)) {
        relative = lua_toboolean(L, 2);
    }
    int page = (relative) ? static_cast<int>(control->getCurrentPageNo()) + val : val - 1;

    const size_t pageCount = control->getDocument()->getPageCount();
    if (pageCount == 0) {
        return 0;
    }
    const int first = 0;
    const int last = static_cast<int>(pageCount) - 1;
    const auto target = static_cast<size_t>(std::clamp(page, first, last));
    if (target != control->getCurrentPageNo() && xoj::plugin::PluginCallScope::takeBackPlace(control)) {
        control->getScrollHandler()->jumpToPage(target);
    } else {
        control->getScrollHandler()->scrollToPage(target);
    }

    return 0;
}

/**
 * Scrolls to the position relatively (by default) or absolutely (whole layout)
 *
 * @param x number
 * @param y number
 * @param relative boolean
 *
 * Example 1: app.scrollToPos(20,10)
 * scrolls 20 pixel right and 10 pixel down from current position (relative mode)
 *
 * Example 2: app.scrollToPos(200, 50, false)
 * scrolls to absolute pixel coordinates (200, 50) from top left corner of the layout (absolute mode)
 **/
static int applib_scrollToPos(lua_State* L) {
    Control* control = controlWithWindow(L);
    Layout* layout = control->getWindow()->getLayout();

    double dx = checkFinite(L, 1, "x");
    double dy = checkFinite(L, 2, "y");
    bool relative = true;
    if (lua_isboolean(L, 3)) {
        relative = lua_toboolean(L, 3);
    }

    if (relative) {
        layout->scrollRelative(dx, dy);
    } else {
        layout->scrollAbs(dx, dy);
    }

    return 0;
}

/**
 * Obtains the current absolute scroll position (position on the whole layout) and width and height of the currently
 * visible window, measured in pixels.
 *
 * @return {x:number, y:number, width:number, height:number}
 *
 * Example: local scrollPos = app.getScrollPos()
 *
 * return value:
 * {
 *     ["x"] = number,
 *     ["y"] = number,
 *     ["width"] = number,
 *     ["height"] = number,
 * }
 **/
static int applib_getScrollPos(lua_State* L) {
    Control* control = controlWithWindow(L);
    auto rect = control->getWindow()->getLayout()->getVisibleRect();

    // create table for current image
    lua_newtable(L);

    // "x": number
    lua_pushnumber(L, rect.x);
    lua_setfield(L, -2, "x");

    // "y": number
    lua_pushnumber(L, rect.y);
    lua_setfield(L, -2, "y");

    // "width": number
    lua_pushnumber(L, rect.width);
    lua_setfield(L, -2, "width");

    // "height": number
    lua_pushnumber(L, rect.height);
    lua_setfield(L, -2, "height");
    return 1;
}

/**
 * Gets the display DPI.
 *
 * @return integer displayDpi dpi of the display
 *
 * Example: app.getDisplayDpi()
 **/
static int applib_getDisplayDpi(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    int dpi = round_cast<int>(control->getZoomControl()->getZoom100Value() * Util::DPI_NORMALIZATION_FACTOR);
    lua_pushinteger(L, dpi);

    return 1;
}


/**
 * Gets the current zoom.
 *
 * @return double current zoom level
 *
 * Example: app.getZoom()
 **/
static int applib_getZoom(lua_State* L) {
    Plugin* plugin = Plugin::getPluginFromLua(L);
    Control* control = plugin->getControl();
    double zoom = control->getZoomControl()->getZoomReal();
    lua_pushnumber(L, zoom);

    return 1;
}


/**
 * Sets the current zoom.
 *
 * @param zoom number
 *
 * Example: app.setZoom(2.5)
 * Changes zoom level to 2.5
 **/
static int applib_setZoom(lua_State* L) {
    Control* control = controlWithWindow(L);
    ZoomControl* zoomControl = control->getZoomControl();

    double newZoom = checkPositive(L, 1, "The zoom") * zoomControl->getZoom100Value();
    zoomControl->setZoomFitMode(false);
    zoomControl->startZoomSequence();
    zoomControl->zoomSequenceChange(newZoom, false);
    zoomControl->endZoomSequence();

    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::viewFunctions[] = {
        {"scrollToPage", applib_scrollToPage, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"scrollToPos", applib_scrollToPos, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"getScrollPos", applib_getScrollPos, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getDisplayDpi", applib_getDisplayDpi, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"getZoom", applib_getZoom, xoj::plugin::Permission::NONE, xoj::plugin::api::ApiReg::InEdit::YES,
         xoj::plugin::api::IN_DRAW},
        {"setZoom", applib_setZoom, xoj::plugin::Permission::NONE, xoj::plugin::api::NOT_IN_EDIT},
        {"refreshPage", applib_refreshPage},
        {nullptr, nullptr}};

#endif
