/*
 * Xournal++
 *
 * The time budget of a running plugin script, with a bare Lua state
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <chrono>
#include <memory>
#include <thread>

#include <gtest/gtest.h>

#include "plugin/ScriptClock.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

constexpr auto LIMIT = std::chrono::milliseconds(50);  // as for the functions of a plugin's tool

class ScriptClockTest: public ::testing::Test {
protected:
    void SetUp() override {
        luaL_openlibs(L.get());
        lua_register(L.get(), "stall", [](lua_State*) {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            return 0;
        });
        clock.install(L.get());
        clock.setLimit(LIMIT);
    }
    /// Whether the script came to its end
    bool run(const char* script) {
        clock.enter();
        const bool ok = luaL_dostring(L.get(), script) == LUA_OK;
        EXPECT_EQ(ok, !clock.isExpired());
        clock.leave();
        lua_settop(L.get(), 0);
        return ok;
    }

    ScriptClock clock;
    std::unique_ptr<lua_State, decltype(&lua_close)> L{luaL_newstate(), lua_close};
};

/// As when the computer is busy, and the program gets no time for longer than the script may run
TEST_F(ScriptClockTest, oneStallIsNoTimeOfAScriptWithAShortLimit) {
    EXPECT_TRUE(run("local n = 0; for i = 1, 100 do n = n + i end; stall(); for i = 1, 100 do n = n + i end"));
    EXPECT_TRUE(run("stall()")) << "each call has a budget of its own";
}

TEST_F(ScriptClockTest, anEndlessLoopIsStopped) {
    const auto start = ScriptClock::Clock::now();
    EXPECT_FALSE(run("while true do end"));
    EXPECT_GE(ScriptClock::Clock::now() - start, LIMIT);
}

TEST_F(ScriptClockTest, anEndlessLoopOfWaitsIsStopped) { EXPECT_FALSE(run("while true do stall() end")); }

}  // namespace

#endif
