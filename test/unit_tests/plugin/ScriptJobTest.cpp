/*
 * Xournal++
 *
 * A job of a plugin's script, with a bare Lua state: how it is cut, waits and ends
 *
 * Time is what the test says: it goes on by one step in each look at the clock, and in work(). So nothing here depends
 * on how fast the computer is. The file needs nothing but Lua and src/core/plugin/Script{Job,Clock,Memory,Error}, so
 * that it can also be compiled with another version of Lua than the one of the program.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "plugin/ScriptClock.h"
#include "plugin/ScriptError.h"
#include "plugin/ScriptJob.h"
#include "plugin/ScriptMemory.h"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace {

using namespace std::chrono_literals;
using xoj::plugin::ScriptError;
using xoj::plugin::ScriptJob;
using xoj::plugin::ScriptMemory;
using End = ScriptJob::End;
using Strings = std::vector<std::string>;
using Time = ScriptClock::Clock::time_point;
using Duration = ScriptClock::Clock::duration;

constexpr size_t MIB = 1024 * 1024;

/// Uses all that Lua has, with many calls and results which show whether something was mixed up
const char* const WORK = R"LUA(
local out = {}
local function put(...)
    local all = table.pack(...)
    for i = 1, all.n do all[i] = tostring(all[i]) end
    out[#out + 1] = table.concat(all, ',')
end
local function id(...) return ... end
local mt = {
    __index = function(t, k) local a = { id(k), k } return a[1] .. #a end,
    __newindex = function(t, k, v) rawset(t, id(k), id(v) * 2) end,
    __add = function(a, b) local s = {} for i = 1, 3 do s[i] = id(i) end return #s end,
    __lt = function(a, b) local x = { id(1) } return x[1] == 1 end,
    __le = function(a, b) return id(false) end,
    __concat = function(a, b) local x = { id('c') } return x[1] end,
    __eq = function() return id({}) ~= nil end,
    __call = function(self, ...) local t = { id(...) } return #t, table.unpack(t) end,
    __len = function() local x = { 1, id(2) } return #x end,
}
for r = 1, 3 do
    local a, b = setmetatable({}, mt), setmetatable({}, mt)
    a.set = r
    put(a.foo .. 'x' .. tostring(r), a + b, a < b, a <= b, a .. b, a == b, #a, a.set, (a(1, 2, {} and 3)))
    -- Errors after a pause, and nested
    put(pcall(function(...)
        local t = { ... }
        for i = 1, #t do t[i] = { id(t[i]) } end
        put(pcall(function() id() error({}, 0) end) == false)
        error(t[2][1] .. ' mine', 0)
    end, 1, r, 3))
    put(xpcall(function(...) return id(...) end, print, 1, nil, 3))
    put(xpcall(function() id() error('x', 0) end, function(m) return 'H' .. id(m) end))
    put(select(2, xpcall(function() local n = id(nil) return n.x end, function(m) return (m:gsub('^.-:%d+: ', '')) end)))
    -- Closures, upvalues, varargs, tail calls
    local s = 0
    for i = 1, 20 do local f = function() s = s + id(i) return { s } end s = f()[1] end
    put(s)
    local function va(n, ...) if n == 0 then return ... end return va(n - 1, n, ...) end
    put(va(10))
    -- Iterators of all kinds
    local w = {}
    for word in ('the quick ' .. ('brown '):rep(r) .. 'fox'):gmatch('%a+') do w[#w + 1] = id(word):upper() end
    put(table.unpack(w))
    for i, v in ipairs({ 5, 6, 7 }) do put(i, id(v)) end
    for k in function(_, i) i = (i or 0) + id(1) if i < 5 then return i end end do put(k) end
    for k, v in pairs(setmetatable({}, { __pairs = function() id() return next, { x = 1 } end })) do put(k, v) end
    -- What cannot be paused inside
    put((('a-b-c'):gsub('%a', function(c) return id(c) .. id(r) end)))
    local t = { 5, 3, 9, 1 }
    table.sort(t, function(x, y) return id(x) < id(y) end)
    put(table.unpack(t))
    put(tostring(setmetatable({}, { __tostring = function() return id('T') end })))
    put(load(function() local p = w[1] and 'return 4' w[1] = nil return id(p) end)())
    -- Coroutines of the script
    local gen = coroutine.wrap(function(x) for i = 1, 5 do x = x + coroutine.yield(id(i) + x) end return 'end' end)
    put(gen(1), gen(2), gen(3), gen(4), gen(5), gen(6))
    local co = coroutine.create(function() id() error('inside', 0) end)
    put(coroutine.resume(co))
    put(coroutine.status(co))
    put(pcall(coroutine.wrap(function() error('wrapped', 0) end)))
    -- Loops with steps, goto
    local n = 0
    for i = 10, 1, -3 do n = n + i for j = i, i + 0.5, 0.25 do n = n + id(j) end end
    put(n)
    do local i = 0 ::top:: i = i + id(1) if i < 7 then goto top end put(i) end
end
CLOSE
return table.concat(out, '|')
)LUA";

/// Lua 5.4 and later
const char* const WORK_CLOSE = R"LUA(
local log = {}
local function closing(name) return setmetatable({}, { __close = function(_, e) log[#log + 1] = name .. id(tostring(e)) end }) end
do
    local a <close> = closing('a')
    local b <close>, c <const> = closing('b'), id(4)
    log[#log + 1] = 'open' .. id(c)
end
put(pcall(function() local d <close> = closing('d') id() error('e', 0) end))
for k in next, { 1 }, nil, closing('for') do id(k) end
put((function() local r <close> = closing('r') return id(1, 2, 3) end)())
put(table.unpack(log))
)LUA";

std::string work() {
    std::string text = WORK;
    return text.replace(text.find("CLOSE"), 5, LUA_VERSION_NUM >= 504 ? WORK_CLOSE : "");
}

class ScriptJobTest: public ::testing::Test {
public:  // The functions of the script use it
    static inline Time time{};
    static inline Duration perLook{};
    static inline ScriptJobTest* self = nullptr;

    void SetUp() override {
        self = this;
        time = Time() + 1h;
        perLook = 100us;
        clock.setTime(+[]() { return time += perLook; });
        clock.setLimit(10s);
        L = luaL_newstate();
        memory.install(L);
        clock.install(L);
        luaL_openlibs(L);
        add("report", [](lua_State* L) {
            self->lines.emplace_back(luaL_tolstring(L, 1, nullptr));
            return 0;
        });
        // A function of the application which takes 1 ms
        add("work", [](lua_State*) {
            time += 1ms;
            return 0;
        });
        // Waits until the test calls `wake`, and returns its argument twice
        add("wait", [](lua_State* L) {
            lua_settop(L, 1);
            return ScriptJob::wait(
                    L, "wait", [](ScriptJob::Wake w) { self->wake = std::move(w); },
                    [held = self->held](lua_State* L) {
                        lua_pushvalue(L, 1);
                        return 2;
                    });
        });
        add("waitAtOnce", [](lua_State* L) {
            return ScriptJob::wait(
                    L, "waitAtOnce", [](const ScriptJob::Wake& w) { w(); },
                    [](lua_State* L) {
                        lua_pushliteral(L, "at once");
                        return 1;
                    });
        });
        add("fail", [](lua_State* L) { return ScriptJob::fail(L, luaL_checkstring(L, 1)); });
        add("cancel", [](lua_State*) {
            self->job->cancel();
            return 0;
        });
    }
    void TearDown() override {
        job.reset();
        EXPECT_EQ(calls, 0);
        lua_close(L);
        EXPECT_EQ(memory.getUsed(), 0U);
        self = nullptr;
    }

    /// As applib_guarded() calls the functions of the program
    void add(const char* name, lua_CFunction function) {
        lua_pushcfunction(L, function);
        lua_pushcclosure(
                L, [](lua_State* L) { return ScriptJob::call(L, lua_tocfunction(L, lua_upvalueindex(1))); }, 1);
        lua_setglobal(L, name);
    }

    /// A call of the script which is no job. Its result or its error, as a text
    std::string call(const std::string& code) {
        clock.enter();
        if (luaL_loadbuffer(L, code.data(), code.size(), "=script") == LUA_OK) {
            lua_pcall(L, 0, 1, 0);
        }
        clock.leave();
        std::string result = luaL_tolstring(L, -1, nullptr);
        lua_settop(L, 0);
        return result;
    }

    void start(std::string code, ScriptJob::Limits limits = {}) {
        ended.reset();
        asked = false;
        code = "local function run() " + code + "\nend\nresult = run()";
        ScriptJob::Host host;
        host.run = [this](const std::function<void()>& piece) {
            const Time before = time;
            ++calls;
            clock.enter();
            piece();
            clock.leave();
            --calls;
            ++slices;
            longest = std::max(longest, time - before);
        };
        host.schedule = [this]() { asked = true; };
        host.over = [this](End how, const std::string& text) {
            EXPECT_FALSE(ended) << "told twice";
            ended = how;
            message = text;
        };
        slices = 0;
        longest = {};
        job = std::make_unique<ScriptJob>(
                L, clock, memory, limits,
                [code](lua_State* L) {
                    if (luaL_loadbuffer(L, code.data(), code.size(), "=script") != LUA_OK) {
                        throw std::runtime_error(lua_tostring(L, -1));
                    }
                    return 0;
                },
                std::move(host));
    }
    /// As the main loop does, until the job ends or waits
    void drive(const std::function<void()>& between = {}, int most = 1000000) {
        while (!ended && std::exchange(asked, false) && most-- > 0) {
            job->step();
            EXPECT_EQ(lua_gettop(L), 0) << "something was left on the stack";
            if (!ended && between) {
                between();
            }
        }
    }
    /// What the job ended with: its result, or the reason
    std::string outcome() {
        if (!ended) {
            return "(not ended)";
        }
        switch (*ended) {
            case End::DONE: {
                lua_getglobal(L, "result");
                std::string result = luaL_tolstring(L, -1, nullptr);
                lua_settop(L, 0);
                return result;
            }
            case End::FAILED:
                return "failed: " + message;
            case End::CANCELLED:
                return "cancelled";
            case End::TOO_LONG:
                return "too long";
            case End::TOO_MUCH_MEMORY:
                return "too much memory";
        }
        return "";
    }
    std::string run(const std::string& code, ScriptJob::Limits limits = {}) {
        start(code, limits);
        drive();
        return outcome();
    }

    ScriptMemory memory;
    ScriptClock clock;
    lua_State* L = nullptr;
    std::unique_ptr<ScriptJob> job;
    std::optional<End> ended;
    std::string message;
    ScriptJob::Wake wake;
    std::shared_ptr<int> held;
    Strings lines;
    bool asked = false;
    int calls = 0;
    int slices = 0;
    Duration longest{};  ///< Slice
};

// Pauses

TEST_F(ScriptJobTest, theResultsAreTheSameWithAndWithoutPauses) {
    const std::string expected = call(work());
    ASSERT_GT(expected.size(), 700U) << expected;
    long pauses = 0;
    for (int looks = 0; looks <= 40; ++looks) {
        for (const bool collects: {false, true}) {
            start("return (function() " + work() + " end)()", {.slice = looks * perLook});
            drive([&]() {
                ++pauses;
                if (collects) {
                    lua_gc(L, LUA_GCCOLLECT, 0);
                }
                // Another function of the script between the slices
                ASSERT_EQ(call("local t = {} for i = 1, 50 do t[i] = { i } end return #t"), "50");
            });
            ASSERT_EQ(outcome(), expected) << looks << " looks for each slice, collects: " << collects;
        }
    }
    EXPECT_GT(pauses, 10000);
}

TEST_F(ScriptJobTest, aLoopWithoutAnyCallIsCut) {
    const std::string loop = "local s = 0 for i = 1, 1000000 do s = s + i % 7 end return s";
    EXPECT_EQ(run(loop), call(loop));
    EXPECT_GT(slices, 50);
    EXPECT_LE(longest, 10ms);
}

TEST_F(ScriptJobTest, slicesStayShortIfTheScriptMostlyCallsC) {
    EXPECT_EQ(run("for i = 1, 300 do work() end return 'done'"), "done");
    EXPECT_LE(longest, 10ms) << "without the look at calls it is all of them";
    EXPECT_GT(slices, 30);
}

TEST_F(ScriptJobTest, slicesStayShortBetweenTheStepsOfACoroutineOfTheScript) {
    EXPECT_EQ(run("local n = 0 for i in coroutine.wrap(function() for i = 1, 100 do work() coroutine.yield(i) end end) "
                  "do "
                  "n = n + i end return n"),
              "5050");
    EXPECT_LE(longest, 11ms);
    EXPECT_GT(slices, 10);
}

TEST_F(ScriptJobTest, thereIsNoLimitForAllSlicesTogether) {
    clock.setLimit(100ms);
    EXPECT_EQ(run("for i = 1, 2000 do work() end return 'done'"), "done");
}

TEST_F(ScriptJobTest, theErrorOfTheScriptIsTheMessage) {
    EXPECT_EQ(run("for i = 1, 20 do work() end error('broken')"), "failed: script:1: broken");
    EXPECT_EQ(run("local t for i = 1, 20 do work() end return t.x").substr(0, 24), "failed: script:1: attemp");
    EXPECT_EQ(run("error(setmetatable({}, { __tostring = function() work() return 'made' end }))"), "failed: made");
    EXPECT_EQ(run("error({}, 0)").substr(0, 14), "failed: table:");
    EXPECT_EQ(run("this is no Lua").substr(0, 16), "failed: script:1");
}

TEST_F(ScriptJobTest, aCallAfterTheEndOfAJobIsAsBefore) {
    EXPECT_EQ(run("for i = 1, 20 do work() end return 1"), "1");
    EXPECT_EQ(call("for i = 1, 200 do work() end return 2"), "2");
    clock.setLimit(100ms);
    EXPECT_EQ(call("while true do work() end"), "script:1: time limit of the script exceeded");
}

// coroutine.yield() of the script

TEST_F(ScriptJobTest, aYieldOutsideOfACoroutineIsTheUsualError) {
    const std::string plain = call("return select(2, pcall(coroutine.yield, 1, 2))");
    EXPECT_NE(plain.find("outside a coroutine"), std::string::npos) << plain;
    EXPECT_EQ(run("local ok, e = pcall(coroutine.yield, 1, 2) work() return e"), plain);
    EXPECT_EQ(run("coroutine.yield() report('went on')"), "failed: " + plain);
    EXPECT_EQ(lines, Strings{});
}

// Waiting

TEST_F(ScriptJobTest, aFunctionWaitsUntilItIsWoken) {
    start("local a, b = wait('x') return a .. b");
    drive();
    EXPECT_FALSE(ended);
    job->step();  // Nobody has woken it
    EXPECT_FALSE(ended);
    EXPECT_FALSE(asked);
    wake();
    EXPECT_TRUE(asked);
    wake();
    drive();
    EXPECT_EQ(outcome(), "xx");
    wake();  // The job is over
}

TEST_F(ScriptJobTest, waitingWorksInsideOfPcallMetamethodsAndIterators) {
    start(R"LUA(
        local s = {}
        s[1] = select(2, pcall(function() return (wait('a')) end))
        s[2] = setmetatable({}, { __index = function(_, k) return (wait(k)) end }).b
        s[3] = setmetatable({}, { __index = wait })
        s[3] = type(s[3].c)
        for v in function(_, i) return (wait(i and 'd' or 'c')) end do s[4] = v if v == 'd' then break end end
        s[5] = select(2, xpcall(function() wait('e') error('f', 0) end, function(m) return m .. '!' end))
        return table.concat(s, ' '))LUA");
    while (!ended) {
        drive();
        if (!ended) {
            wake();
        }
    }
    EXPECT_EQ(outcome(), "a b table d f!");
}

TEST_F(ScriptJobTest, whatIsThereAtOnceIsNotWaitedFor) { EXPECT_EQ(run("return waitAtOnce()"), "at once"); }

TEST_F(ScriptJobTest, waitingWhereLuaCannotPauseIsAnErrorWhichCanBeCaught) {
    const std::string text =
            " waits and cannot be used inside of a coroutine, onLine, or a function which string.gsub or "
            "table.sort calls";
    for (const std::string inside:
         {"('x'):gsub('x', function() wait() end)", "table.sort({ 2, 1 }, function() wait() return false end)",
          "coroutine.wrap(function() wait() end)()",
          "tostring(setmetatable({}, { __tostring = function() wait() end }))"}) {
        // coroutine.wrap() of Lua 5.4 adds the place once more
        const std::string caught = run("local ok, e = pcall(function() " + inside + " end) work() return e");
        EXPECT_TRUE(caught.ends_with("script:1: wait" + text)) << inside << ": " << caught;
        EXPECT_EQ(run(inside), "failed: " + caught) << inside;
    }
    EXPECT_EQ(call("wait()"), "script:1: wait waits, and only a running job can do that");
}

TEST_F(ScriptJobTest, aFunctionMayWaitMoreThanOnce) {
    add("twice", [](lua_State* L) {
        const auto start = [](ScriptJob::Wake w) { self->wake = std::move(w); };
        return ScriptJob::wait(L, "twice", start, [start, text = std::string("first ")](lua_State* L) {
            lua_pushstring(L, text.c_str());
            const int results = ScriptJob::wait(L, "twice", start, [](lua_State* L) {
                lua_pushliteral(L, "second");
                lua_concat(L, 2);
                return 1;
            });
            EXPECT_EQ(text, "first ") << "it was destroyed while it ran";
            return results;
        });
    });
    start("return twice()");
    drive();
    wake();
    drive();
    EXPECT_FALSE(ended);
    wake();
    drive();
    EXPECT_EQ(outcome(), "first second");
}

TEST_F(ScriptJobTest, anExceptionBeforeOrAfterAPauseIsALuaError) {
    add("throwAtOnce", [](lua_State* L) {
        return ScriptJob::wait(L, "throwAtOnce",
                               [](const ScriptJob::Wake&) { throw std::runtime_error("cannot start"); }, {});
    });
    add("throwLater", [](lua_State* L) {
        return ScriptJob::wait(
                L, "throwLater", [](const ScriptJob::Wake& w) { w(); },
                [](lua_State*) -> int { throw std::runtime_error("reading failed"); });
    });
    add("scriptError", [](lua_State* L) {
        return ScriptJob::wait(
                L, "scriptError", [](const ScriptJob::Wake& w) { w(); },
                [](lua_State*) -> int { throw ScriptError("no such page"); });
    });
    add("luaError", [](lua_State* L) {
        return ScriptJob::wait(
                L, "luaError", [](const ScriptJob::Wake& w) { w(); },
                [](lua_State* L) -> int { return luaL_error(L, "bad value"); });
    });
    for (const auto& [name, text]:
         {std::pair("throwAtOnce", "cannot start"), std::pair("throwLater", "reading failed"),
          std::pair("scriptError", "script:1: no such page"), std::pair("luaError", "script:1: bad value")}) {
        const std::string code = std::string(name) + "()";
        EXPECT_EQ(run("local ok, e = pcall(" + std::string("function() ") + code + " end) work() return e"), text);
        EXPECT_EQ(run(code), std::string("failed: ") + text);
    }
}

// The script or the program ends it

TEST_F(ScriptJobTest, failCannotBeCaught) {
    for (const std::string code:
         {"fail('no')", "pcall(fail, 'no')", "while true do pcall(fail, 'no') end",
          "xpcall(function() fail('no') end, function() report('handler') end)",
          "while true do pcall(string.gsub, 'x', 'x', function() while true do pcall(fail, 'no') end end) end",
          "while true do pcall(table.sort, { 1, 2 }, function() fail('no') end) end",
          "while true do pcall(coroutine.wrap(function() while true do pcall(fail, 'no') end end)) end",
          "while true do pcall(coroutine.wrap(function() ('x'):gsub('x', function() fail('no') end) end)) end"}) {
        EXPECT_EQ(run(code + " report('went on')"), "failed: no") << code;
        EXPECT_EQ(lines, Strings{}) << code;
    }
    EXPECT_EQ(call("fail('x')"), "script:1: this job has ended");
}

TEST_F(ScriptJobTest, itIsCancelledBetweenTwoSlices) {
    start("while true do pcall(work) end");
    drive({}, 5);
    ASSERT_FALSE(ended);
    job->cancel();
    EXPECT_EQ(outcome(), "cancelled");
    job->cancel();
    job->step();
}

TEST_F(ScriptJobTest, itIsCancelledBeforeItsFirstSlice) {
    start("report('ran')");
    job->cancel();
    EXPECT_EQ(outcome(), "cancelled");
    EXPECT_EQ(lines, Strings{});
}

TEST_F(ScriptJobTest, itIsCancelledFromInsideOfASlice) {
    EXPECT_EQ(run("while true do pcall(cancel) report('went on') end"), "cancelled");
    EXPECT_EQ(run("while true do pcall(string.gsub, 'x', 'x', function() pcall(cancel) report('went on') end) end"),
              "cancelled");
    EXPECT_EQ(lines, Strings{});
}

TEST_F(ScriptJobTest, whatAWaitingFunctionHoldsIsLetGoWhenTheJobEnds) {
    held = std::make_shared<int>();
    start("wait()");
    drive();
    EXPECT_EQ(held.use_count(), 2);
    job->cancel();
    EXPECT_EQ(outcome(), "cancelled");
    EXPECT_EQ(held.use_count(), 1);
    asked = false;
    wake();
    EXPECT_FALSE(asked);
}

TEST_F(ScriptJobTest, whatAWaitingFunctionHeldIsLetGoWhileTheJobGoesOn) {
    held = std::make_shared<int>();
    start("wait() while true do work() end");
    drive();
    wake();
    drive({}, 3);
    ASSERT_FALSE(ended);
    EXPECT_EQ(held.use_count(), 1);
}

TEST_F(ScriptJobTest, aJobWhichIsDestroyedTellsNothing) {
    start("while true do work() end");
    drive({}, 3);
    job.reset();
    EXPECT_FALSE(ended);
    EXPECT_EQ(call("return 1"), "1");
}

TEST_F(ScriptJobTest, itCanBeDestroyedWhenItIsOver) {
    start("return 1");
    drive();
    start("held = nil");
    job->cancel();
    // As the plugin does. What the function has is still there
    bool told = false;
    ScriptJob::Host host;
    host.run = [](const std::function<void()>& piece) { piece(); };
    host.schedule = []() {};
    host.over = [&told, &owner = job, text = std::string(100, 'x')](End, const std::string&) {
        owner.reset();
        EXPECT_EQ(text, std::string(100, 'x'));
        told = true;
    };
    job = std::make_unique<ScriptJob>(
            L, clock, memory, ScriptJob::Limits{}, [](lua_State* L) { return luaL_loadstring(L, "") * 0; },
            std::move(host));
    job->step();
    EXPECT_TRUE(told);
    EXPECT_FALSE(job);
}

TEST_F(ScriptJobTest, theCoroutineIsCollectedAfterTheJob) {
    EXPECT_EQ(run("weak = setmetatable({ (coroutine.running()) }, { __mode = 'v' }) return type(weak[1])"), "thread");
    EXPECT_EQ(call("return type(weak[1])"), "nil");
    const size_t before = memory.getUsed();
    EXPECT_EQ(run("local t = {} for i = 1, 100000 do t[i] = { i } end return 1"), "1");
    EXPECT_LT(memory.getUsed(), before + 100000);
}

TEST_F(ScriptJobTest, anErrorOfAFinalizerDoesNoHarm) {
    EXPECT_EQ(run("local t = setmetatable({}, { __gc = function() report('gc') error('in gc') end }) return 1"), "1");
    EXPECT_EQ(lines, Strings{"gc"});
}

TEST_F(ScriptJobTest, theStateCanBeClosedAfterAJobWhichIsNotFinished) {
    start("local keep = setmetatable({}, { __gc = function() report('collected') end }) while true do work() end");
    drive({}, 3);
    job->cancel();
    EXPECT_EQ(lines, Strings{"collected"});
}

#if LUA_VERSION_NUM >= 504
TEST_F(ScriptJobTest, variablesAreClosedHoweverTheJobEnds) {
    // Before 5.4.3 Lua closes them without telling the error
    const std::string ERROR_WHILE_CLOSING = LUA_VERSION_RELEASE_NUM >= 50403 ? "closed mine" : "closed nil";
    const std::string variable = "local c <close> = setmetatable({}, { __close = function(_, e) work() "
                                 "report('closed ' .. tostring(e)) end }) ";
    run(variable + "work()");
    run(variable + "error('mine', 0)");
    run(variable + "fail('no')");
    start(variable + "while true do work() end");
    drive({}, 3);
    job->cancel();
    start(variable + "wait()");
    drive();
    job->cancel();
    EXPECT_EQ(lines, (Strings{"closed nil", ERROR_WHILE_CLOSING, "closed nil", "closed nil", "closed nil"}));
}

TEST_F(ScriptJobTest, variablesAreClosedAfterALimit) {
    const std::string variable =
            "local c <close> = setmetatable({}, { __close = function() work() report('closed') end }) ";
    clock.setLimit(100ms);
    EXPECT_EQ(run("pcall(function() " + variable +
                  "while true do pcall(string.gsub, 'x', 'x', function() while true do work() end end) end end)"),
              "too long");
    EXPECT_EQ(run("pcall(function() " + variable +
                  "while true do pcall(string.gsub, 'x', 'x', function() fail('no') end) end end)"),
              "failed: no");
    EXPECT_EQ(run(variable + "local t = {} while true do t[#t + 1] = { #t } end", {.memory = 20 * MIB}),
              "too much memory");
    EXPECT_EQ(lines, (Strings{"closed", "closed", "closed"}));
}

TEST_F(ScriptJobTest, anErrorWhileClosingReplacesTheOneBefore) {
    EXPECT_EQ(run("local c <close> = setmetatable({}, { __close = function() error('second', 0) end }) error('first', "
                  "0)"),
              "failed: second");
}

TEST_F(ScriptJobTest, closingHasAnEnd) {
    start("local c <close> = setmetatable({}, { __close = function() while true do work() end end }) wait()");
    drive();
    const Time before = time;
    job->cancel();
    EXPECT_EQ(outcome(), "cancelled");
    EXPECT_LE(time - before, 300ms);
}
#endif

// One step which cannot be cut

TEST_F(ScriptJobTest, aStepWhichCannotBeCutIsStoppedAfterTheTimeLimit) {
    clock.setLimit(200ms);
    for (const std::string code:
         {"('x'):gsub('x', function() while true do work() end end)",
          "while true do pcall(string.gsub, 'x', 'x', function() while true do pcall(work) end end) end",
          "while true do pcall(coroutine.wrap(function() while true do pcall(work) end end)) end"}) {
        EXPECT_EQ(run(code + " report('went on')"), "too long") << code;
        EXPECT_LE(longest, 500ms) << code;
    }
    EXPECT_EQ(lines, Strings{});
}

// Memory

constexpr ScriptJob::Limits SMALL{.memory = 20 * MIB};

TEST_F(ScriptJobTest, aJobWhichNeedsTooMuchMemoryFailsAndTheScriptGoesOn) {
    for (const std::string code: {"local t = {} for i = 1, 1e9 do t[i] = { i } end",
                                  "local t = {} while true do pcall(function() t[#t + 1] = { #t } end) end",
                                  "while true do pcall(string.rep, 'x', 1e8) end",
                                  "('x'):gsub('x', function() while true do pcall(string.rep, 'x', 1e8) end end)",
                                  "while true do pcall(coroutine.wrap(function() string.rep('x', 1e8) end)) end"}) {
        EXPECT_EQ(run(code + " report('went on')", SMALL), "too much memory") << code;
        EXPECT_EQ(call("local t = {} for i = 1, 1000 do t[i] = { i } end return #t"), "1000");
    }
    EXPECT_EQ(lines, Strings{});
}

TEST_F(ScriptJobTest, garbageDoesNotCount) {
    EXPECT_EQ(run("local n = 0 for i = 1, 300 do n = n + #string.rep('x', 1000000 + i) end return n", SMALL),
              "300045150");
    EXPECT_EQ(run("collectgarbage('stop') for i = 1, 1000000 do local t = { i } end collectgarbage('restart') return 1",
                  SMALL),
              "1");
}

TEST_F(ScriptJobTest, theLimitIsForSlicesOnly) {
    start("wait() return 'done'", SMALL);
    drive();
    EXPECT_EQ(call("big = string.rep('x', 3e7) return #big").substr(0, 8), "30000000");
    EXPECT_EQ(call("big = nil collectgarbage() return 1"), "1");
    wake();
    drive();
    EXPECT_EQ(outcome(), "done");
    EXPECT_EQ(call("return #string.rep('x', 3e7)").substr(0, 8), "30000000");
}

/// They would skip destructors: a lock would stay locked
TEST_F(ScriptJobTest, aFunctionOfTheProgramGetsNoErrorForALittleTooMuch) {
    add("take", [](lua_State* L) {
        lua_newtable(L);
        const int count = static_cast<int>(luaL_checkinteger(L, 1));
        for (int i = 1; i <= count; ++i) {
            lua_newuserdata(L, 1000);  // No C++ object: this one gets the error in the end
            lua_rawseti(L, -2, i);
        }
        self->lines.emplace_back("came through");
        return 1;
    });
    EXPECT_EQ(run("return #take(1000)", SMALL), "1000");
    EXPECT_EQ(run("local t = take(24000) report('went on') return #t", SMALL), "too much memory");
    EXPECT_EQ(run("local t = pcall(take, 60000) report('went on')", SMALL), "too much memory") << "there is an end";
    EXPECT_EQ(lines, (Strings{"came through", "came through"}));
}

TEST_F(ScriptJobTest, garbageOfTheProgramDoesNotEndTheJob) {
    add("litter", [](lua_State* L) {
        for (int i = 0; i < 48; ++i) {
            lua_newuserdata(L, MIB);
            lua_pop(L, 1);
        }
        return 0;
    });
    lua_gc(L, LUA_GCSTOP, 0);
    EXPECT_EQ(run("for i = 1, 5 do litter() end return 'done'", SMALL), "done");
}

// Somebody else has the coroutine

TEST_F(ScriptJobTest, nobodyElseGoesOnWithTheJob) {
    for (const std::string code: {"for i = 1, 100 do n = n + 1 work() end", "while true do n = n + 1 end",
                                  "wait() while true do n = n + 1 end"}) {
        start("n = 0 kept = coroutine.running() " + code);
        drive({}, 3);
        ASSERT_FALSE(ended);
        const std::string before = call("return n");
        EXPECT_EQ(call("return select(2, coroutine.resume(kept, 1, 2, 3))").find("cannot") == std::string::npos, false);
        EXPECT_EQ(call("return n"), before);
        if (wake) {
            wake();
        }
        asked = true;
        drive();
        EXPECT_EQ(outcome(), "failed: cannot resume dead coroutine");
        EXPECT_EQ(call("return n"), before);
    }
}

TEST_F(ScriptJobTest, aJobWhichIsOverCannotBeResumed) {
    start("n = 0 kept = coroutine.running() while true do n = n + 1 work() end");
    drive({}, 3);
    job->cancel();
    const std::string before = call("return n");
    EXPECT_EQ(call("return tostring(coroutine.resume(kept))"), "false");
    EXPECT_EQ(call("return n"), before);
}

#if LUA_VERSION_NUM >= 504
TEST_F(ScriptJobTest, aJobWhichTheScriptHasClosedFails) {
    start("kept = coroutine.running() while true do work() end");
    drive({}, 3);
    EXPECT_EQ(call("return tostring(coroutine.close(kept))"), "true");
    asked = true;
    drive();
    EXPECT_EQ(outcome(), "failed: cannot resume dead coroutine");
}
#endif

}  // namespace

#endif
