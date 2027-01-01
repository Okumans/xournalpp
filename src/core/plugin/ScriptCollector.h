/*
 * Xournal++
 *
 * Collects the garbage of a script in small steps
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <utility>  // for exchange

#include "ScriptClock.h"  // for ScriptClock

extern "C" {
#include <lua.h>  // for lua_State
}

namespace xoj::plugin {

/**
 * Lua collects only while a script allocates. What a job leaves behind may be as much as its limit, and would stay for
 * as long as the plugin does nothing. All at once would take most of a second then.
 */
class ScriptCollector {
public:
    /// From now on all that is garbage now is to be collected
    void begin() {
        // The one which runs may have seen it when it was in use
        cycles = 2;
    }

    /// Collects for about this long, longer only if a single step of Lua does. Calls functions of the script for __gc
    /// @return whether there is more to do
    bool step(lua_State* L, const ScriptClock& clock, ScriptClock::Clock::duration time) {
        until = clock.now() + time;
        this->clock = &clock;
        // Protected: in Lua 5.3 a function for __gc can raise an error
        lua_pushcfunction(L, [](lua_State* state) {
            static_cast<ScriptCollector*>(lua_touserdata(state, 1))->collect(state);
            return 0;
        });
        lua_pushlightuserdata(L, this);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
            lua_pop(L, 1);
        }
        return cycles > 0;
    }

private:
    void collect(lua_State* L) {
#if LUA_VERSION_NUM >= 504
        // Steps have no end in the generational mode
        generational = lua_gc(L, LUA_GCINC, 0, 0, 0) == LUA_GCGEN || generational;
#endif
        // Lua begins to free with all that is dead up to the first object in use, in one go. What the job has made last
        // comes first: without this one that would be everything
        lua_newtable(L);
        while (cycles > 0 && clock->now() < until) {
            if (lua_gc(L, LUA_GCSTEP, 0) != 0) {
                --cycles;
            }
        }
#if LUA_VERSION_NUM >= 504
        if (cycles == 0 && std::exchange(generational, false)) {
            lua_gc(L, LUA_GCGEN, 0, 0);
        }
#endif
    }

    const ScriptClock* clock = nullptr;
    ScriptClock::Clock::time_point until;
    int cycles = 0;             ///< Which are still to be completed
    bool generational = false;  ///< The mode which the script has chosen
};

}  // namespace xoj::plugin

#endif
