/*
 * Xournal++
 *
 * xoj.process.run with onLine, onOutput and onErrorLine: what a program writes reaches the script while it runs, the
 * window goes on, and process:stop() ends it
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/Control.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "Talker.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;
using xoj::test::isAlive;
using xoj::test::readPid;
using xoj::test::runMainLoop;
using xoj::test::talkerInLua;
using xoj::test::waitFor;

class PluginLiveOutputTest: public LuaApiTest {
protected:
    void SetUp() override {
        LuaApiTest::SetUp();
        destroyMessageDialogs();
        pump();
    }
    void TearDown() override {
        destroyMessageDialogs();
        LuaApiTest::TearDown();
    }

    TestPlugin& withTalker(const std::string& script) { return load(talkerInLua() + script); }

    static bool reports(const TestPlugin& p, size_t count, double seconds = 30) {
        return waitFor([&] { return p.output().size() >= count; }, seconds);
    }
};

TEST_F(PluginLiveOutputTest, onLineGetsEveryLineWithoutItsEnd) {
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'print', 'a\nb\r\nc\rd\r', 'sleep', '100', 'print', '\n\ne', 'eprint', 'oops'},
            onLine = function(line, cut) report('[' .. line .. ']', cut) end,
            onDone = function(r) report('done', r.code, r.stdout, r.stderr, r.stopped) end })LUA");
    ASSERT_TRUE(reports(p, 7));
    EXPECT_EQ(p.output(), (Strings{"[a] false", "[b] false", "[c] false", "[d] false", "[] false", "[e] false",
                                   "done 0 nil oops false"}))
            << "a \\r and a \\n which arrive one after the other end one line";
}

TEST_F(PluginLiveOutputTest, linesArriveWhileTheProgramRuns) {
    auto& p = withTalker(R"LUA(
        local process
        process = xoj.process.run{ argv = {talker, 'print', 'first\n', 'sleep', '60000'},
            onLine = function(line) report(line) process:cancel() end,
            onDone = function() report('done') end })LUA");
    ASSERT_TRUE(reports(p, 1, 10));
    runMainLoop(200);
    EXPECT_EQ(p.output(), Strings{"first"});
}

TEST_F(PluginLiveOutputTest, onErrorLineGetsTheErrorOutput) {
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'print', 'out', 'eprint', '1 3\r2 3\r'},
            onErrorLine = function(line) report(line) end,
            onDone = function(r) report('done', r.stdout, r.stderr) end })LUA");
    ASSERT_TRUE(reports(p, 3));
    EXPECT_EQ(p.output(), (Strings{"1 3", "2 3", "done out nil"}));
}

TEST_F(PluginLiveOutputTest, onOutputGetsPiecesWithWholeCharacters) {
    // The Thai letter arrives in two parts, a byte which is no UTF-8 stays, and an unfinished letter ends it
    auto& p = withTalker(R"LUA(
        local all = ''
        xoj.process.run{ argv = {talker, 'hex', '61e0b8', 'sleep', '200', 'hex', '81ff62', 'sleep', '200', 'hex', 'e0'},
            onOutput = function(text) all = all .. text report(text:byte(1, -1) and #text) end,
            onDone = function(r) report('done', r.stdout, all == 'a\224\184\129\255b\224') end })LUA");
    ASSERT_TRUE(reports(p, 4));
    EXPECT_EQ(p.output(), (Strings{"1", "5", "1", "done nil true"}));
}

TEST_F(PluginLiveOutputTest, optionsWhichDoNotExistAreAnError) {
    EXPECT_EQ(run(talkerInLua() + R"LUA(
        local function problem(options)
            options.argv = {talker}
            local ok, e = pcall(xoj.process.run, options)
            report(ok, (tostring(e):gsub('^.-:%d+: ', '')))
        end
        problem{ onLines = function() end }
        problem{ onLine = function() end, onOutput = function() end }
        problem{ onLine = 'x' }
        problem{ 'x' })LUA"),
              (Strings{"false \"onLines\" is not an option of xoj.process.run",
                       "false \"onLine\" and \"onOutput\" cannot both be given", "false \"onLine\" must be a function",
                       "false The options of xoj.process.run have names"}));
}

TEST_F(PluginLiveOutputTest, nothingIsLostWhileTheApplicationIsBlockedLongerThanTheProgramLives) {
    control->block("job");
    auto& p = withTalker(R"LUA(
        local n, wrong = 0, 0
        xoj.process.run{ argv = {talker, 'pid', 'own', 'spawn', 'child', '30000', 'lines', '28000'},
            onLine = function(line) n = n + 1 if line ~= tostring(n) then wrong = wrong + 1 end end,
            onDone = function() report(n, wrong) end })LUA");
    runMainLoop(2500);  // Longer than what a program leaves behind is waited for
    EXPECT_TRUE(p.output().empty());
#ifdef __linux__
    // 28,000 lines fit into the pipe and what waits for the script: the last of them are in the pipe of a program which
    // is gone
    EXPECT_FALSE(isAlive(readPid(p.dir / "own")));
#endif
    control->unblock("job");
    EXPECT_TRUE(reports(p, 1, 60));
    EXPECT_EQ(p.output(), Strings{"28000 0"});
    xoj::test::endProgram(readPid(p.dir / "child"));
}

TEST_F(PluginLiveOutputTest, theWindowGoesOnWhileASlowScriptReadsWithoutEnd) {
    auto& p = withTalker(R"LUA(
        local n = 0
        process = xoj.process.run{ argv = {talker, 'endless'}, onLine = function()
            n = n + 1
            local from = os.clock()
            while os.clock() - from < 0.001 do end
        end }
        function tell() report(n) end)LUA");
    struct Frames {
        int count = 0;
        int late = 0;
        gint64 last = g_get_monotonic_time();
    } frames;
    const guint id = g_timeout_add_full(
            G_PRIORITY_HIGH_IDLE + 20, 16,
            +[](gpointer data) -> gboolean {
                auto* frames = static_cast<Frames*>(data);
                const gint64 now = g_get_monotonic_time();
                frames->late += now - frames->last > 120000;
                frames->last = now;
                ++frames->count;
                return G_SOURCE_CONTINUE;
            },
            &frames, nullptr);
    runMainLoop(2000);
    g_source_remove(id);
    EXPECT_GT(frames.count, 60) << "of 125: a turn of 8 ms, then as long for the application";
    EXPECT_LE(frames.late, 3) << "a turn which takes too long keeps a frame waiting";
    ASSERT_TRUE(p.call("tell"));
    const int lines = std::stoi(p.output().at(0));
    EXPECT_GT(lines, 100);
    EXPECT_LT(lines, 2100);
}

TEST_F(PluginLiveOutputTest, aScriptWhichFailsIsStoppedAfterThreeFailuresInARow) {
    auto& p = withTalker(R"LUA(
        local function broken() error('broken') end  -- one place, so one message
        local n = 0
        xoj.process.run{ argv = {talker, 'lines', '3', 'sleep', '60000'},
            onLine = function() n = n + 1 report(n) if n ~= 2 then broken() end end,
            onDone = function(r) report('done', r.stopped, n) end }
        local m = 0
        xoj.process.run{ argv = {talker, 'lines', '100', 'sleep', '60000'},
            onLine = function() m = m + 1 broken() end,
            onDone = function(r) report('second', r.stopped, m) end })LUA");
    ASSERT_TRUE(reports(p, 4, 10));
    runMainLoop(300);
    const Strings out = p.output();
    EXPECT_NE(std::find(out.begin(), out.end(), "second true 3"), out.end());
    EXPECT_EQ(std::find(out.begin(), out.end(), "done true 3"), out.end()) << "one call which works begins anew";
    EXPECT_EQ(messageDialogs().size(), 1U);
}

TEST_F(PluginLiveOutputTest, aCallbackHas200Ms) {
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'lines', '10', 'sleep', '60000'},
            onLine = function() report('line') while true do end end,
            onDone = function(r) report('done', r.stopped) end })LUA");
    ASSERT_TRUE(reports(p, 4, 10));
    EXPECT_EQ(p.output(), (Strings{"line", "line", "line", "done true"}));
}

TEST_F(PluginLiveOutputTest, stopEndsTheProgramAndAllItStartedAndCallsOnDone) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'pid', 'own', 'spawn', 'child', '60000', 'endless'},
            onLine = function() end,
            onDone = function(r) report('done', r.stopped, r.signal) end }
        function stop() process:stop() process:stop() end
        function again() process:stop() end)LUA");
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "own") > 0 && readPid(p.dir / "child") > 0; }));
    const long own = readPid(p.dir / "own");
    const long child = readPid(p.dir / "child");
    runMainLoop(200);
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 1, 10));
#ifdef _WIN32
    EXPECT_TRUE(p.output().at(0).starts_with("done true"));
#else
    EXPECT_EQ(p.output(), Strings{"done true 15"});
#endif
    EXPECT_TRUE(waitFor([&] { return !isAlive(own) && !isAlive(child); }));
    EXPECT_TRUE(p.call("again"));
    runMainLoop(200);
    EXPECT_EQ(p.output().size(), 1U);
}

TEST_F(PluginLiveOutputTest, aProgramWhichGoesOnAfterStopIsKilledAfter2Seconds) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'ignore-term', 'print', 'ready\n', 'sleep', '60000'},
            onLine = function(line) report(line) end,
            onDone = function(r) report('done', r.stopped, r.signal) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(reports(p, 1, 10));
    const auto from = std::chrono::steady_clock::now();
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 2, 10));
    const auto took = std::chrono::steady_clock::now() - from;
    EXPECT_GE(took, std::chrono::milliseconds(1800));
#ifndef _WIN32
    EXPECT_EQ(p.output().at(1), "done true 9");
#endif
}

TEST_F(PluginLiveOutputTest, afterStopNoMoreLinesComeAndTheOutputIsReadAway) {
    // The program waits to write: it can only end when what it writes is still read
    auto& p = withTalker(R"LUA(
        local process, n = nil, 0
        process = xoj.process.run{ argv = {talker, 'lines', '1000000'},
            onLine = function()
                n = n + 1
                if n == 10 then process:stop() end
            end,
            onDone = function(r) report('done', r.stopped, n) end })LUA");
    ASSERT_TRUE(reports(p, 1, 20));
    EXPECT_EQ(p.output(), Strings{"done true 10"});
}

TEST_F(PluginLiveOutputTest, cancelAndReloadFromOnLineAreSafe) {
    auto& p = withTalker(R"LUA(
        local process
        process = xoj.process.run{ argv = {talker, 'lines', '1000', 'sleep', '60000'},
            onLine = function() report('line') process:cancel() process:cancel() process:stop() end,
            onDone = function() report('done') end })LUA");
    ASSERT_TRUE(reports(p, 1, 10));
    runMainLoop(300);
    EXPECT_EQ(p.output(), Strings{"line"});
}

TEST_F(PluginLiveOutputTest, errorLinesArriveWhileThereIsMuchOutput) {
    auto& p = withTalker(R"LUA(
        local process
        process = xoj.process.run{ argv = {talker, 'eprint-later', '300', 'oops\n', 'endless'},
            onLine = function() local t = os.clock() while os.clock() - t < 0.001 do end end,
            onErrorLine = function(line) report(line) process:cancel() end })LUA");
    EXPECT_TRUE(reports(p, 1, 10)) << "much output kept the error output away";
    EXPECT_EQ(p.output(), Strings{"oops"});
}

TEST_F(PluginLiveOutputTest, theApplicationHasTimeBetweenTheTurns) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'endless'},
            onLine = function() local t = os.clock() while os.clock() - t < 0.001 do end end }
        function cancel() process:cancel() end)LUA");
    runMainLoop(300);
    int calls = 0;
    const guint id = g_timeout_add_full(
            G_PRIORITY_DEFAULT_IDLE + 10, 1,  // After the turns
            +[](gpointer data) -> gboolean {
                ++*static_cast<int*>(data);
                return G_SOURCE_CONTINUE;
            },
            &calls, nullptr);
    runMainLoop(2000);
    g_source_remove(id);
    EXPECT_TRUE(p.call("cancel"));  // Else a turn which takes no rest would keep the test from ending
    EXPECT_GT(calls, 30) << "what comes after the turns was never reached";
    EXPECT_TRUE(p.output().empty());
}

TEST_F(PluginLiveOutputTest, theApplicationHasAsLongAsACallTookAlsoWhenNothingWaitedThen) {
    // The second line arrives 50 ms after the call for the first one has ended
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'sleep', '500', 'print', 'a\n', 'sleep', '200', 'print', 'b\n', 'sleep', '60000'},
            onLine = function(line)
                report(line)
                if line == 'a' then local t = os.clock() while os.clock() - t < 0.15 do end end
            end })LUA");
    // Above the turns: it sees a call right after its end
    struct Seen {
        const TestPlugin& plugin;
        std::vector<gint64> at;
    } seen{p, {}};
    const guint id = g_timeout_add_full(
            G_PRIORITY_HIGH, 2,
            +[](gpointer data) -> gboolean {
                auto* seen = static_cast<Seen*>(data);
                while (seen->at.size() < seen->plugin.output().size()) {
                    seen->at.push_back(g_get_monotonic_time());
                }
                return G_SOURCE_CONTINUE;
            },
            &seen, nullptr);
    EXPECT_TRUE(waitFor([&] { return seen.at.size() >= 2; }, 10));
    g_source_remove(id);
    ASSERT_EQ(seen.at.size(), 2U);
    EXPECT_GE(seen.at[1] - seen.at[0], 120000) << "microseconds";
}

#ifndef _WIN32
TEST_F(PluginLiveOutputTest, whatTheProgramStartedHasItsTwoSecondsAfterStop) {
    // The program ends at once when it is asked to; what it started, which holds no output, needs a second
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'child', 'worker', 'quiet', 'tidy', '800', 'tidied', 'ready', ';',
                'sleep', '60000'},
            onDone = function(r) report('done', r.stopped, r.signal) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(waitFor([&] { return fs::exists(p.dir / "ready"); }, 10));
    const auto from = std::chrono::steady_clock::now();
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 1, 10));
    EXPECT_EQ(p.output(), Strings{"done true 15"});
    EXPECT_TRUE(fs::exists(p.dir / "tidied")) << "it was killed before its 2 seconds were over";
    EXPECT_LT(std::chrono::steady_clock::now() - from, std::chrono::milliseconds(1900))
            << "nothing is left, so nothing is waited for";
    xoj::test::endProgram(readPid(p.dir / "worker"));
}

TEST_F(PluginLiveOutputTest, whatDoesNotEndAfterStopIsKilledAfter2Seconds) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'child', 'worker', 'quiet', 'ignore-term', 'pid', 'ready',
                'sleep', '60000', ';', 'sleep', '60000'},
            onDone = function(r) report('done', r.stopped) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "ready") > 0; }, 10));
    const long worker = readPid(p.dir / "worker");
    const auto from = std::chrono::steady_clock::now();
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 1, 10));
    EXPECT_GE(std::chrono::steady_clock::now() - from, std::chrono::milliseconds(1800));
    EXPECT_TRUE(waitFor([&] { return !isAlive(worker); }));
    xoj::test::endProgram(worker);
}
#endif

TEST_F(PluginLiveOutputTest, stoppedSaysThatStopWasCalledBeforeOnDone) {
    // The program has ended by itself, and lines still wait for the script
    auto& p = withTalker(R"LUA(
        local process, n = nil, 0
        process = xoj.process.run{ argv = {talker, 'pid', 'own', 'lines', '1000'},
            onLine = function() n = n + 1 local t = os.clock() while os.clock() - t < 0.002 do end end,
            onDone = function(r) report(r.stopped, r.code, n < 1000) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "own") > 0 && !isAlive(readPid(p.dir / "own")); }, 10));
    runMainLoop(200);
    ASSERT_TRUE(p.output().empty());
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 1, 10));
    EXPECT_EQ(p.output(), Strings{"true 0 true"});
}

TEST_F(PluginLiveOutputTest, stopEndsTheWaitForWhatWritesOnAfterTheProgram) {
    // What the program left behind writes without end, to a script which is slower: onDone does not come by itself
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'child', 'writer', 'shared', 'endless', ';', 'exit', '0'},
            onLine = function() local t = os.clock() while os.clock() - t < 0.001 do end end,
            onDone = function(r) report(r.stopped, r.code) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "writer") > 0; }, 10));
    const long writer = readPid(p.dir / "writer");
    runMainLoop(2500);
    EXPECT_TRUE(p.output().empty());
    ASSERT_TRUE(p.call("stop"));
    EXPECT_TRUE(reports(p, 1, 10));
    EXPECT_EQ(p.output(), Strings{"true 0"});
    EXPECT_TRUE(waitFor([&] { return !isAlive(writer); }));
    xoj::test::endProgram(writer);
}

class PluginLiveOutputLifeTest: public InstalledPluginTest {
protected:
    void SetUp() override { destroyMessageDialogs(); }
};

TEST_F(PluginLiveOutputLifeTest, onLineCanReloadItsPlugin) {
    install(talkerInLua() + R"LUA(
report('loaded')
local marker = io.open(resultFile .. '.again')
if marker then marker:close() return end
io.open(resultFile .. '.again', 'w'):close()
xoj.process.run{ argv = {talker, 'lines', '1000', 'sleep', '60000'},
                 onLine = function() report('line') xoj.plugin.reload() end }
)LUA");
    files.push_back(result.string() + ".again");
    EXPECT_TRUE(waitFor([&] {
        const Lines lines = output();
        return std::count(lines.begin(), lines.end(), "loaded") == 2;
    }));
    runMainLoop(300);
    const Lines lines = output();
    EXPECT_LE(std::count(lines.begin(), lines.end(), "line"), 3) << "the old script hears no more";
}

}  // namespace

#endif
