/*
 * Xournal++
 *
 * Lua API, module xoj.events: what changed, told when the application is idle
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <array>         // for array
#include <cstring>       // for strcmp
#include <memory>        // for make_shared
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"           // for Control
#include "control/events/ChangeSet.h"  // for ChangeSet, Event
#include "model/Document.h"            // for Document
#include "model/XojPage.h"             // for XojPage
#include "plugin/Plugin.h"             // for Plugin

#include "Common.h"
#include "Tables.h"

namespace {
/// In the order of xoj::events::Event
constexpr std::array<const char*, xoj::events::EVENT_COUNT> EVENT_NAMES = {
        "documentReplaced",   "pageListChanged", "pagesEdited", "selectionChanged",
        "currentPageChanged", "toolChanged",     "saved",       "settingsChanged"};

void setInteger(lua_State* L, const char* key, size_t value) {
    lua_pushinteger(L, static_cast<lua_Integer>(value));
    lua_setfield(L, -2, key);
}
}  // namespace

bool xoj::plugin::api::pushChange(lua_State* L, Control* control, xoj::events::Event event,
                                  const xoj::events::ChangeSet& set, const std::string& plugin) {
    using xoj::events::Event;
    if (event == Event::SETTINGS) {
        const auto own = set.settings.find(plugin);
        if (own == set.settings.end()) {
            return false;
        }
        lua_newtable(L);
        const std::string& origin = own->second.origin;
        lua_pushlstring(L, origin.data(), origin.size());
        lua_setfield(L, -2, "origin");
        lua_newtable(L);
        lua_Integer n = 0;
        for (const std::string& name: own->second.names) {
            lua_pushlstring(L, name.data(), name.size());
            lua_rawseti(L, -2, ++n);
        }
        lua_setfield(L, -2, "names");
        return true;
    }
    lua_newtable(L);
    lua_pushlstring(L, set.origin.data(), set.origin.size());
    lua_setfield(L, -2, "origin");

    Document* doc = control->getDocument();
    std::shared_lock lock(*doc);
    if (event == Event::DOCUMENT_REPLACED || event == Event::PAGE_LIST) {
        setInteger(L, "pageCount", doc->getPageCount());
    } else if (event == Event::CURRENT_PAGE) {
        setInteger(L, "page", control->getCurrentPageNo() + 1);
    } else if (event == Event::PAGES_EDITED) {
        lua_newtable(L);
        lua_Integer n = 0;
        for (const PageRef& page: set.editedPages) {
            // A page which was deleted since has no number: it is left out
            if (const size_t number = doc->indexOf(page); number != npos) {
                lua_newtable(L);
                setInteger(L, "page", number + 1);
                setInteger(L, "revision", page->getRevision());
                lua_rawseti(L, -2, ++n);
            }
        }
        lua_setfield(L, -2, "pages");
        if (n == 0) {
            lock.unlock();
            lua_pop(L, 1);
            return false;
        }
    }
    return true;
}

/**
 * Calls a function after something changed. The changes are collected and told once, when the application is idle,
 * never in the middle of an edit, a gesture or a job. All that happens in one delivery comes in this order:
 *
 *  - "documentReplaced": a document was opened, closed or made new. `pageCount`: its pages. All of them are also told
 *    as edited.
 *  - "pageListChanged": pages were inserted, deleted or moved. `pageCount`: how many there are
 *  - "pagesEdited": the content of pages changed. `pages`: a list of {page:integer, revision:integer}, the number of
 *    each page at the time of the delivery and a number which grows with each edit of it. Pages which were deleted
 *    since are left out. Many pages come in several deliveries of at most 20.
 *  - "selectionChanged"
 *  - "currentPageChanged": `page`: the number of the current page
 *  - "toolChanged": another tool was chosen (not another color or size), see app.getToolInfo()
 *  - "saved": the document was saved
 *  - "settingsChanged": settings of this plugin were set or removed, see xoj.settings, or changed by the user in the
 *    preferences: then `origin` is "". `names`: a list of their names,
 *    sorted. Setting a value which a setting has already is no change.
 *
 * Every table has `origin`: the id of the plugin whose changes these are, or "" for the user or for several. A function
 * may change the document or a setting itself: then it is called again in the next delivery, with its own id as origin.
 * One which does this 8 times in a row without the user doing anything is switched off.
 *
 * A call has 200 ms. A function which fails 3 times in a row is switched off until the plugin is loaded again.
 *
 * @param event string one of the names above
 * @param run function gets the table
 * @return Subscription
 *
 * Example:
 * local sub = xoj.events.on("pagesEdited", function(change)
 *     for _, p in ipairs(change.pages) do print(p.page, p.revision) end
 * end)
 */
static int applib_eventsOn(lua_State* L) {
    lua_settop(L, 2);
    const char* name = luaL_checkstring(L, 1);
    size_t event = 0;
    while (event < EVENT_NAMES.size() && std::strcmp(EVENT_NAMES[event], name) != 0) {
        ++event;
    }
    if (event == EVENT_NAMES.size()) {
        return luaL_error(L, "There is no event \"%s\"", name);
    }
    luaL_checktype(L, 2, LUA_TFUNCTION);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    lua_newtable(L);
    luaL_setmetatable(L, xoj::plugin::api::SUBSCRIPTION_METATABLE);
    int id = 0;
    {
        lua_pushvalue(L, 2);
        auto run = std::make_shared<LuaFunction>(*plugin, L);  // takes it off the stack
        id = plugin->addEventHandler(static_cast<xoj::events::Event>(event), std::move(run));
    }
    lua_pushinteger(L, id);
    lua_setfield(L, -2, "id");
    return 1;
}

/**
 * Ends the subscription. Calling it again does nothing.
 *
 * Example: sub:remove()
 */
static int applib_subscriptionRemove(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    int isInteger = 0;
    const lua_Integer id = lua_tointegerx(L, -1, &isInteger);
    if (!isInteger) {
        return luaL_error(L, "This is not a subscription: call it with a colon, as in subscription:remove()");
    }
    Plugin::getPluginFromLua(L)->removeEventHandler(static_cast<int>(id));
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::eventsFunctions[] = {{"on", applib_eventsOn}, {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::subscriptionMethods[] = {{"remove", applib_subscriptionRemove},
                                                                          {nullptr, nullptr}};

#endif
