/*
 * Xournal++
 *
 * The time budget of a running plugin script
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for min
#include <chrono>     // for steady_clock, milliseconds

extern "C" {
#include <lauxlib.h>  // for luaL_error
#include <lua.h>      // for lua_sethook
}

/**
 * Stops a script which runs for too long. A hook looks at the clock every few instructions and at every call and
 * return. One step between two looks counts at most MAX_STEP, and at most a fifth of a short limit: a step which takes
 * longer is spent waiting inside C code (a dialog, a program, a library), or the computer was busy with something else.
 * That is not the script's own time. It still counts a little, so that an endless loop of waits ends too; a script
 * which has to wait many times sets a longer timeLimit in its plugin.ini.
 *
 * Once the time is over, every further step raises an error, so that a script which catches errors ends too. Calls
 * inside a call share the budget of the outermost one, unless they get their own, see OwnLimit.
 *
 * The hook cannot stop a single long call inside C. Coroutines inherit the hook.
 *
 * What C++ does for the script and whose length the script does not choose (applying its edit, reading a picture) is
 * not counted, see Uncounted. That ends after MAX_UNCOUNTED in one call, or a loop of edits would never be stopped.
 */
class ScriptClock {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto DEFAULT_LIMIT = std::chrono::seconds(10);
    static constexpr auto MAX_STEP = std::chrono::milliseconds(50);
    static constexpr auto MAX_UNCOUNTED = std::chrono::seconds(2);
    static constexpr int INSTRUCTIONS = 1000;

private:
    struct Budget {
        Clock::duration limit = DEFAULT_LIMIT;
        Clock::duration used{};
        Clock::duration uncounted{};
        Clock::time_point last{};
        int paused = 0;
        bool expired = false;

        void restart() {
            used = {};
            uncounted = {};
            expired = false;
            last = Clock::now();
        }
    };

public:
    /// To be called once, before the state creates any coroutine
    void install(lua_State* L) {
        *static_cast<ScriptClock**>(lua_getextraspace(L)) = this;
        set(L, INSTRUCTIONS);
    }

    void setLimit(Clock::duration newLimit) { budget.limit = newLimit; }
    Clock::duration getLimit() const { return budget.limit; }

    void enter() {
        if (depth++ == 0) {
            budget.restart();
        }
    }
    void leave() { --depth; }
    bool isRunning() const { return depth > 0; }

    /**
     * While one of these exists, no time is counted. What was used before stays used.
     * If earlier ones of the same call took MAX_UNCOUNTED together, it counts as one step of the script. A single
     * long one is never counted.
     */
    class Uncounted {
    public:
        explicit Uncounted(ScriptClock& clock): clock(clock) { clock.pause(); }
        ~Uncounted() { clock.resume(); }
        Uncounted(const Uncounted&) = delete;
        Uncounted& operator=(const Uncounted&) = delete;

    private:
        ScriptClock& clock;
    };

    /**
     * A call made while one of these exists has a time of its own, which is never more than the limit was before. If
     * it runs inside another call, that one goes on afterwards, also if this one was stopped: what the user does while
     * a script waits must not end the script. For the other one all of it is one step.
     */
    class OwnLimit {
    public:
        OwnLimit(ScriptClock& clock, Clock::duration limit): clock(clock), before(clock.budget) {
            clock.budget = {.limit = std::min(before.limit, limit)};
            clock.budget.restart();
        }
        ~OwnLimit() { clock.budget = before; }
        OwnLimit(const OwnLimit&) = delete;
        OwnLimit& operator=(const OwnLimit&) = delete;

    private:
        ScriptClock& clock;
        const Budget before;
    };

    /// Whether the running call was stopped
    bool isExpired() const { return budget.expired; }

private:
    void pause() {
        if (depth > 0 && budget.paused++ == 0) {
            const auto now = Clock::now();
            budget.used += step(now);
            budget.last = now;
        }
    }
    void resume() {
        if (depth > 0 && --budget.paused == 0) {
            const auto now = Clock::now();
            if (budget.uncounted >= MAX_UNCOUNTED) {
                budget.used += step(now);
            }
            budget.uncounted += now - budget.last;
            budget.last = now;
        }
    }

    /// What the time since the last look counts
    Clock::duration step(Clock::time_point now) const {
        return std::min({now - budget.last, Clock::duration(MAX_STEP), budget.limit / 5});
    }

    bool tick() {
        if (depth == 0 || budget.paused > 0) {
            return depth > 0 && budget.expired;
        }
        const auto now = Clock::now();
        budget.used += step(now);
        budget.last = now;
        budget.expired = budget.expired || budget.used > budget.limit;
        return budget.expired;
    }

    static void set(lua_State* L, int instructions) {
        lua_sethook(L, hook, LUA_MASKCALL | LUA_MASKRET | LUA_MASKCOUNT, instructions);
    }

    static void hook(lua_State* L, lua_Debug*) {
        ScriptClock* self = *static_cast<ScriptClock**>(lua_getextraspace(L));
        if (self->tick()) {
            set(L, 1);
            luaL_error(L, "time limit of the script exceeded");
        } else if (lua_gethookcount(L) != INSTRUCTIONS) {
            set(L, INSTRUCTIONS);
        }
    }

    Budget budget;
    int depth = 0;
};

#endif
