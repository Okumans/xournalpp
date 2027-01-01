/*
 * Xournal++
 *
 * process:write, process:closeInput and the env of xoj.process.run: a program is talked to while it runs, and one which
 * does not read, ends or is stopped holds nothing up
 *
 * @license GNU GPLv2 or later
 */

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

class PluginLiveInputTest: public LuaApiTest {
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

TEST_F(PluginLiveInputTest, aCalculatorAnswersOneLineAfterTheOtherAlsoWhenOnLineWrites) {
    auto& p = withTalker(R"LUA(
        local n = 0
        local process
        process = xoj.process.run{ argv = {talker, 'echo'}, keepInput = true,
            onLine = function(line)
                n = n + 1
                if tonumber(line) ~= n then report('wrong', line) end
                if n < 500 then process:write((n + 1) .. '\n') else process:closeInput() end
            end,
            onDone = function(r) report('done', r.code, n) end }
        process:write('1\n'))LUA");
    ASSERT_TRUE(waitFor([&] { return !p.output().empty() && p.output().back().starts_with("done"); }, 30));
    EXPECT_EQ(p.output().back(), "done 0 500");
    for (const std::string& line: p.output()) {
        EXPECT_EQ(line.find("wrong"), std::string::npos);
    }
}

TEST_F(PluginLiveInputTest, aConverterGetsTheInputThenWhatIsWrittenThenItsEnd) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'echo'}, input = 'first ', keepInput = true,
            onDone = function(r) report('done', r.code, r.stdout) end }
        report(process:write('second '), process:write(''), process:write('third'))
        process:closeInput()
        process:closeInput()
        report(process:write('late')))LUA");
    ASSERT_TRUE(reports(p, 3));
    EXPECT_EQ(p.output(), (Strings{"true true true", "nil closed", "done 0 first second third"}));
}

TEST_F(PluginLiveInputTest, aVeryLargeInputArrivesWholeAndInItsOrder) {
    // Much more than a pipe holds, written while the program writes it back: both directions at once
    auto& p = withTalker(R"LUA(
        local sent, got = {}, {}
        for i = 1, 300 do sent[i] = string.format('%06d', i) .. ('x'):rep(i * 100) end
        local process = xoj.process.run{ argv = {talker, 'echo'}, keepInput = true,
            onOutput = function(text) got[#got + 1] = text end,
            onDone = function() local a = table.concat(got) report(a == table.concat(sent), #a) end }
        report(process:write(('y'):rep(0)))
        local all = true
        for i = 1, #sent do all = process:write(sent[i]) and all end
        report(all)
        process:closeInput()
        report(process:write('late')))LUA");  // closed, although much of what came before still waits
    ASSERT_TRUE(reports(p, 4));
    EXPECT_EQ(p.output(), (Strings{"true", "true", "nil closed", "true 4516800"}));
}

TEST_F(PluginLiveInputTest, aProgramWhichDoesNotReadHoldsNothingUp) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'sleep', '60000'}, keepInput = true,
            onDone = function(r) report('done', r.stopped) end }
        local MiB = ('x'):rep(1024 * 1024)
        function fill()
            report(process:write(MiB:rep(32)))
            report(process:write('y'))  -- the pipe took a part of the first: there is room for that much again
            local ok, problem
            for _ = 1, 33 do ok, problem = process:write(MiB) if not ok then break end end
            report(ok, problem)
            report(pcall(process.write, process, MiB:rep(32) .. 'z'))
        end
        function stop() process:stop() report(process:write('z')) end)LUA");
    ASSERT_TRUE(p.call("fill"));
    const Strings out = p.output();
    ASSERT_EQ(out.size(), 4U);
    EXPECT_EQ(out[0], "true");
    EXPECT_EQ(out[2], "nil full");
    EXPECT_TRUE(out[3].starts_with("false ")) << out[3];
    EXPECT_NE(out[3].find("32 MiB"), std::string::npos) << out[3];

    int frames = 0;
    const guint id = g_timeout_add_full(
            G_PRIORITY_HIGH_IDLE + 20, 16,
            +[](gpointer data) -> gboolean {
                ++*static_cast<int*>(data);
                return G_SOURCE_CONTINUE;
            },
            &frames, nullptr);
    runMainLoop(1000);
    g_source_remove(id);
    EXPECT_GT(frames, 40) << "the window goes on";

    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 6, 10));
    EXPECT_EQ(p.output()[4], "nil closed");
    EXPECT_EQ(p.output()[5], "done true");
}

TEST_F(PluginLiveInputTest, stopClosesTheInputSoThatAProgramCanEnd) {
    // It goes on when it is asked to with TERM, but ends at the end of its input
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'ignore-term', 'print', 'ready\n', 'count'}, keepInput = true,
            onLine = function(line) report(line) end,
            onDone = function(r) report('done', r.code, r.stopped) end }
        function stop() process:stop() end)LUA");
    ASSERT_TRUE(reports(p, 1, 10));
    ASSERT_TRUE(p.call("stop"));
    ASSERT_TRUE(reports(p, 2, 1.5)) << "it was not told that nothing more comes";
    EXPECT_EQ(p.output()[1], "done 0 true");
}

TEST_F(PluginLiveInputTest, writingAfterTheEndOrToAClosedInputSaysClosed) {
    auto& p = withTalker(R"LUA(
        local ended = xoj.process.run{ argv = {talker}, keepInput = true,
            onDone = function() report('done') end }
        local cancelled = xoj.process.run{ argv = {talker, 'sleep', '60000'}, keepInput = true }
        cancelled:cancel()
        report(cancelled:write('x'))
        cancelled:closeInput()
        local deaf = xoj.process.run{ argv = {talker, 'close-input', 'print', 'closed\n', 'sleep', '60000'},
            keepInput = true, onLine = function(line) report(line) end }
        function later()
            report(ended:write('x'))
            ended:closeInput()
            report(deaf:write('x'))
            report(deaf:write('x'))
        end)LUA");
    ASSERT_TRUE(reports(p, 3, 10));
    ASSERT_TRUE(p.call("later"));
    const Strings out = p.output();
    ASSERT_EQ(out.size(), 6U);
    EXPECT_EQ(out[0], "nil closed");
    EXPECT_EQ(out[3], "nil closed");
    EXPECT_EQ(out[5], "nil closed");
}

TEST_F(PluginLiveInputTest, withoutKeepInputWriteIsAnError) {
    const Strings out = run(talkerInLua() + R"LUA(
        local p = xoj.process.run{ argv = {talker}, input = 'x' }
        local ok, e = pcall(p.write, p, 'y')
        report(ok, (tostring(e):gsub('^.-:%d+: ', '')))
        p:closeInput()
        p:cancel()
        report(pcall(p.write, p, 'y'))
        report(pcall(xoj.process.run, { argv = {talker}, keepInput = 1 })))LUA");
    ASSERT_EQ(out.size(), 3U);
    EXPECT_EQ(out[0], "false The input of this program is closed: start it with keepInput = true");
    EXPECT_TRUE(out[1].starts_with("false ")) << out[1];
    EXPECT_TRUE(out[2].starts_with("false ")) << out[2];
}

TEST_F(PluginLiveInputTest, whatTheProgramLeftBehindSeesTheEndOfTheInput) {
    // A start script which ends at once and leaves the worker, which reads the same input
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'child', 'worker', 'shared', 'count', ';', 'sleep', '200'},
            keepInput = true, onDone = function(r) report('done', r.code, r.stdout) end }
        process:write('abc'))LUA");
    EXPECT_TRUE(reports(p, 1, 10));
    xoj::test::endProgram(readPid(p.dir / "worker"));
    EXPECT_EQ(p.output(), Strings{"done 0 3"});
}

TEST_F(PluginLiveInputTest, aPluginWhichGoesWhileAWriteWaitsTakesItsProgramWithIt) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'pid', 'own', 'sleep', '60000'}, keepInput = true,
            onDone = function() report('done') end }
        process:write(('x'):rep(8 * 1024 * 1024))
        function onUnload() report(process:write('last word')) end)LUA");  // accepted; it may not arrive
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "own") > 0; }));
    const long own = readPid(p.dir / "own");
    ASSERT_TRUE(p.unload());
    runMainLoop(300);
    EXPECT_TRUE(waitFor([&] { return !isAlive(own); }));
    EXPECT_EQ(p.output(), Strings{"true"});
}

TEST_F(PluginLiveInputTest, envSetsAndTakesAwayVariables) {
    g_setenv("XOJ_TEST_KEPT", "kept", true);
    g_setenv("XOJ_TEST_TAKEN", "there", true);
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'env', 'XOJ_TEST_KEPT', 'env', 'XOJ_TEST_TAKEN', 'env', 'XOJ_TEST_NEW',
                'env', 'XOJ_TEST_EMPTY'},
            env = { XOJ_TEST_TAKEN = false, XOJ_TEST_NEW = 'a b=c ก', XOJ_TEST_EMPTY = '' },
            onDone = function(r) report((r.stdout:gsub('\r?\n', '|'))) end })LUA");
    EXPECT_TRUE(reports(p, 1, 10));
    EXPECT_EQ(p.output(), Strings{"kept|(unset)|a b=c ก||"});
    g_unsetenv("XOJ_TEST_KEPT");
    g_unsetenv("XOJ_TEST_TAKEN");
}

TEST_F(PluginLiveInputTest, theProgramIsLookedForInThePathOfTheApplication) {
    const fs::path talker = fs::path(xoj::test::talkerPath()).parent_path();
    const std::string before = g_getenv("PATH");
    g_setenv("PATH", (talker.string() + G_SEARCHPATH_SEPARATOR_S + before).c_str(), true);
    auto& p = load(R"LUA(
        xoj.process.run{ argv = {'talker', 'env', 'PATH'}, env = { PATH = '/nowhere' },
            onDone = function(r) report((r.stdout:gsub('%s+$', ''))) end })LUA");
    EXPECT_TRUE(reports(p, 1, 10));
    EXPECT_EQ(p.output(), Strings{"/nowhere"});
    g_setenv("PATH", before.c_str(), true);
}

TEST_F(PluginLiveInputTest, envCannotLoadCodeIntoAProgram) {
    const Strings out = run(talkerInLua() + R"LUA(
        for _, name in ipairs{ 'LD_PRELOAD', 'LD_AUDIT', 'LD_LIBRARY_PATH', 'DYLD_INSERT_LIBRARIES', 'DYLD_X' } do
            local ok, e = pcall(xoj.process.run, { argv = {talker}, env = { [name] = '/tmp/x' } })
            report(not ok and tostring(e):find('env.' .. name .. ' is not allowed', 1, true) ~= nil)
            report(pcall(xoj.process.run, { argv = {talker}, env = { [name] = false } }))
        end)LUA");
    ASSERT_EQ(out.size(), 10U);
    for (size_t i = 0; i < out.size(); ++i) {
        EXPECT_TRUE(out[i].starts_with(i % 2 ? "false " : "true")) << i << " " << out[i];
    }
}

TEST_F(PluginLiveInputTest, aWrongEnvIsAnErrorWhichShowsNoValue) {
    const Strings out = run(talkerInLua() + R"LUA(
        for _, env in ipairs{ 'x', { [''] = 'secret' }, { ['a=b'] = 'secret' }, { ['a\0'] = 'secret' },
                              { 'secret' }, { KEY = true }, { KEY = 12345 }, { KEY = 'secret\0' } } do
            local ok, e = pcall(xoj.process.run, { argv = {talker}, env = env })
            report(ok, (tostring(e):gsub('^.-:%d+: ', '')))
        end)LUA");
    ASSERT_EQ(out.size(), 8U);
    for (const std::string& line: out) {
        EXPECT_TRUE(line.starts_with("false ")) << line;
        EXPECT_EQ(line.find("secret"), std::string::npos) << line;
        EXPECT_EQ(line.find("12345"), std::string::npos) << line;
    }
}

}  // namespace

#endif
