/*
 * Xournal++
 *
 * Lua API, module xoj: functions which are called again and again
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <memory>  // for make_shared

#include "plugin/Plugin.h"  // for Plugin

#include "Common.h"
#include "Tables.h"

namespace {
constexpr lua_Integer MIN_INTERVAL_MS = 50;
constexpr lua_Integer MAX_INTERVAL_MS = 2'000'000'000;
}  // namespace

void xoj::plugin::api::pushTimer(lua_State* L, int id) {
    lua_newtable(L);
    luaL_setmetatable(L, TIMER_METATABLE);
    lua_pushinteger(L, id);
    lua_setfield(L, -2, "id");
}

/**
 * Calls a function again and again, until the timer is removed or the plugin ends. The function gets the timer, so that
 * it can remove it: a function which is to run once does that.
 *
 * The next call comes `ms` milliseconds after the last one returned. Calls are not piled up: while a job blocks the
 * application or a gesture runs, the function waits, and is called once afterwards.
 *
 * A call has 200 ms. A function which fails 3 times in a row is ended.
 *
 * @param ms integer milliseconds between two calls, at least 50
 * @param run function gets the Timer
 * @return Timer
 *
 * Example, once after a second:
 * xoj.timer(1000, function(timer)
 *     timer:remove()
 *     xoj.toast("One second later")
 * end)
 */
static int applib_timer(lua_State* L) {
    lua_settop(L, 2);
    const lua_Integer ms = luaL_checkinteger(L, 1);
    if (ms < MIN_INTERVAL_MS) {
        return luaL_error(L, "The interval must be at least %d ms", static_cast<int>(MIN_INTERVAL_MS));
    }
    luaL_argcheck(L, ms <= MAX_INTERVAL_MS, 1, "the interval is too long");
    luaL_checktype(L, 2, LUA_TFUNCTION);
    Plugin* plugin = Plugin::getPluginFromLua(L);

    int id = 0;
    {
        lua_pushvalue(L, 2);
        auto run = std::make_shared<LuaFunction>(plugin->getLuaState(), L);  // takes it off the stack
        id = plugin->addTimer(static_cast<unsigned>(ms), std::move(run));
    }
    xoj::plugin::api::pushTimer(L, id);
    return 1;
}

/**
 * Ends the timer: its function is not called again. Calling this again does nothing.
 *
 * Example: timer:remove()
 */
static int applib_timerRemove(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "id");
    int isInteger = 0;
    const lua_Integer id = lua_tointegerx(L, -1, &isInteger);
    if (!isInteger) {
        return luaL_error(L, "This is not a timer: call it with a colon, as in timer:remove()");
    }
    Plugin::getPluginFromLua(L)->removeTimer(static_cast<int>(id));
    return 0;
}

const xoj::plugin::api::ApiReg xoj::plugin::api::timerFunctions[] = {{"timer", applib_timer}, {nullptr, nullptr}};

const xoj::plugin::api::ApiReg xoj::plugin::api::timerMethods[] = {{"remove", applib_timerRemove}, {nullptr, nullptr}};

#endif
