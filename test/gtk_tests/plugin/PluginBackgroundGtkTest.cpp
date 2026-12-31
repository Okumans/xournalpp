/*
 * Xournal++
 *
 * xoj.timer, xoj.process and xoj.toast: what runs beside a plugin, and that it ends with the plugin
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#ifndef _WIN32
#include <csignal>  // for kill
#endif

#include "control/Control.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "plugin/PluginController.h"
#include "undo/UndoRedoHandler.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;
using xoj::test::runMainLoop;
using xoj::test::toastTexts;
using xoj::test::waitFor;

/// The tests of programs use a shell and its tools
#ifdef _WIN32
#define NEEDS_SH() GTEST_SKIP() << "needs sh"
#else
#define NEEDS_SH() static_cast<void>(0)
#endif

bool isAlive(long pid) {
#ifdef _WIN32
    static_cast<void>(pid);
    return false;
#else
    return pid > 0 && kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}

/// The number a script wrote into the file, 0 while there is none
long readPid(const fs::path& file) {
    long pid = 0;
    std::ifstream(file) >> pid;
    return pid;
}

size_t countOf(const Strings& lines, const std::string& line) {
    return static_cast<size_t>(std::count(lines.begin(), lines.end(), line));
}

class PluginBackgroundTest: public LuaApiTest {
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

    /// Waits for the script to have reported this many lines
    static bool reports(const TestPlugin& p, size_t count, double seconds = 10) {
        return waitFor([&] { return p.output().size() >= count; }, seconds);
    }

    /// Runs `argv = {"sh", "-c", script}` and returns what onDone reported, with the given Lua expression
    Strings sh(const std::string& script, const std::string& report, const std::string& options = "") {
        TestPlugin& p = load("xoj.process.run{ argv = {'sh', '-c', [==[" + script + "]==]}, " + options +
                             "onDone = function(r) report(" + report + ") end }");
        EXPECT_TRUE(reports(p, 1));
        return p.output();
    }
};

// ---------------------------------------------------------------- timers

TEST_F(PluginBackgroundTest, aTimerCallsUntilItIsRemoved) {
    auto& p = load(R"LUA(
        local n = 0
        xoj.timer(50, function(timer)
            n = n + 1
            report(n)
            if n == 3 then timer:remove() timer:remove() end
        end))LUA");
    EXPECT_TRUE(p.output().empty()) << "not at once";
    ASSERT_TRUE(reports(p, 3));
    runMainLoop(200);
    EXPECT_EQ(p.output(), (Strings{"1", "2", "3"}));
}

TEST_F(PluginBackgroundTest, aTimerNeedsAnIntervalOfAtLeast50Ms) {
    EXPECT_EQ(run(R"LUA(
        for _, ms in ipairs{49, 0, -5} do
            local ok, e = pcall(xoj.timer, ms, function() end)
            report(ok, e:match('at least 50 ms'))
        end
        local ok = pcall(xoj.timer, 50.5, function() end)
        report(ok, (pcall(xoj.timer, 100)))
        local t = xoj.timer(100, function() end)
        report((pcall(t.remove))))LUA"),
              (Strings{"false at least 50 ms", "false at least 50 ms", "false at least 50 ms", "false false", "false"}))
            << "a number which is no integer, no function, and remove() without a colon";
}

TEST_F(PluginBackgroundTest, aFailingTimerIsReportedOnceAndEndedAfterThreeFailuresInARow) {
    auto& p = load(R"LUA(
        local n = 0
        xoj.timer(50, function()
            n = n + 1
            report(n)
            if n ~= 3 then error('broken') end
        end))LUA");
    ASSERT_TRUE(reports(p, 6));
    runMainLoop(200);
    EXPECT_EQ(p.output(), (Strings{"1", "2", "3", "4", "5", "6"}));
    EXPECT_EQ(messageDialogs().size(), 1U);
}

TEST_F(PluginBackgroundTest, aTimerWhichUsesUpItsTimeIsEnded) {
    auto& p = load(R"LUA(
        xoj.timer(50, function() report('start') while true do end end))LUA");
    ASSERT_TRUE(reports(p, 3));
    runMainLoop(300);
    EXPECT_EQ(p.output().size(), 3U);
}

TEST_F(PluginBackgroundTest, aBlockedApplicationCallsNothingAndPilesNothingUp) {
    auto& p = load(R"LUA(xoj.timer(50, function() report('tick') end))LUA");
    ASSERT_TRUE(reports(p, 1));
    control->block("job");
    const size_t before = p.output().size();
    runMainLoop(300);
    EXPECT_EQ(p.output().size(), before);
    control->unblock("job");
    ASSERT_TRUE(reports(p, before + 1));
    EXPECT_LE(p.output().size(), before + 2) << "the missed calls do not come";
}

TEST_F(PluginBackgroundTest, aTimerWaitsForTheGestureToEnd) {
    auto& p = load(R"LUA(xoj.timer(50, function() report('tick') end))LUA");
    auto send = [&](InputEventType type, double x) {
        auto* input = GTK_XOURNAL(xournal->getWidget())->input;
        const auto origin = view->getPixelPosition();
        InputEvent e;
        e.type = type;
        e.device = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(xournal->getWidget())));
        e.deviceId = device;
        static guint32 time = 0;
        e.timestamp = ++time;
        e.relative = {origin.x + x, origin.y + 300.0};
        e.absolute = e.relative;
        e.button = 1;
        e.state = type == MOTION_EVENT ? GDK_BUTTON1_MASK : GdkModifierType(0);
        e.deviceName = "test device";
        e.deviceClass = INPUT_DEVICE_MOUSE;
        input->dispatchMouseEventForTest(e);
    };
    choose(TOOL_PEN);
    send(BUTTON_PRESS_EVENT, 100);
    send(MOTION_EVENT, 150);
    ASSERT_TRUE(xournal->hasActiveInput());
    const size_t before = p.output().size();
    runMainLoop(300);
    EXPECT_EQ(p.output().size(), before);
    EXPECT_TRUE(xournal->hasActiveInput()) << "the gesture was not ended";
    send(BUTTON_RELEASE_EVENT, 150);
    EXPECT_TRUE(reports(p, before + 1));
}

TEST_F(PluginBackgroundTest, whatATimerChangesIsOneUndoStepOfThePlugin) {
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c) report('[' .. c.origin .. ']') end)
        xoj.timer(50, function(timer)
            timer:remove()
            app.addStrokes{strokes = {{x = {1, 2}, y = {1, 2}}}, allowUndoRedoAction = 'grouped'}
        end))LUA");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Strings{"[test]"});
    EXPECT_EQ(elementCount(), 1U);
    EXPECT_TRUE(canUndo());
    undo();
    EXPECT_EQ(elementCount(), 0U);
    EXPECT_FALSE(canUndo());
}

// ---------------------------------------------------------------- processes

TEST_F(PluginBackgroundTest, onDoneGetsTheExitCodeAndBothOutputs) {
    NEEDS_SH();
    EXPECT_EQ(sh("printf out; printf err >&2; exit 3",
                 "r.code, r.signal, r.stdout, r.stderr, r.stdoutTruncated, r.stderrTruncated"),
              Strings{"3 nil out err false false"});
}

TEST_F(PluginBackgroundTest, onDoneGetsTheSignalWhichEndedTheProgram) {
    NEEDS_SH();
    EXPECT_EQ(sh("kill -TERM $$", "r.code, r.signal"), Strings{"nil 15"});
}

TEST_F(PluginBackgroundTest, argumentsReachTheProgramAsTheyAre) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        xoj.process.run{ argv = {'printf', '%s|', '$HOME; true', 'a b', ''},
                         onDone = function(r) report(r.stdout) end })LUA");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Strings{"$HOME; true|a b||"});
}

TEST_F(PluginBackgroundTest, aProgramWhichCannotBeStartedIsAnError) {
    EXPECT_EQ(run(R"LUA(
        local ok, e = pcall(xoj.process.run, { argv = {'no-such-program-xoj'} })
        report(ok, e:match('Could not start "no%-such%-program%-xoj"') ~= nil)
        ok, e = pcall(xoj.process.run, { argv = {'sh'}, cwd = 'no/such/folder' })
        report(ok, e:match('Could not start') ~= nil)
        for _, argv in ipairs{ {}, {1}, {'a\0b'}, 'ls' } do
            report((pcall(xoj.process.run, { argv = argv })))
        end
        report((pcall(xoj.process.run, { argv = {'sh'}, input = 1 })))
        report((pcall(xoj.process.run, { argv = {'sh'}, onDone = 'x' }))))LUA"),
              (Strings{"false true", "false true", "false", "false", "false", "false", "false", "false"}));
}

TEST_F(PluginBackgroundTest, theWorkingFolderIsThePluginsUnlessSaidOtherwise) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        xoj.process.run{ argv = {'sh', '-c', 'test -f main.lua && printf here'},
                         onDone = function(r) report(r.stdout) end }
        xoj.process.run{ argv = {'pwd'}, cwd = '/', onDone = function(r) report('cwd', (r.stdout:gsub('\n', ''))) end })LUA");
    ASSERT_TRUE(reports(p, 2));
    const Strings out = p.output();
    EXPECT_EQ(countOf(out, "here"), 1U);
    EXPECT_EQ(countOf(out, "cwd /"), 1U);
}

TEST_F(PluginBackgroundTest, theFirstFourMiBOfEachOutputAreKept) {
    NEEDS_SH();
    EXPECT_EQ(sh("head -c 10000000 /dev/zero; head -c 10000000 /dev/zero >&2",
                 "#r.stdout, #r.stderr, r.stdoutTruncated, r.stderrTruncated, r.code"),
              Strings{"4194304 4194304 true true 0"});
}

TEST_F(PluginBackgroundTest, outputWhichIsNotUtf8ComesAsItIs) {
    NEEDS_SH();
    EXPECT_EQ(sh("printf '\\377\\000x'", "#r.stdout, r.stdout:byte(1, -1)"), Strings{"3 255 0 120"});
}

TEST_F(PluginBackgroundTest, inputIsWrittenToTheProgramAndClosed) {
    NEEDS_SH();
    EXPECT_EQ(sh("cat", "r.stdout", "input = 'hello', "), Strings{"hello"});
}

TEST_F(PluginBackgroundTest, withoutInputTheProgramsInputIsEmpty) {
    NEEDS_SH();
    EXPECT_EQ(sh("cat; printf done", "r.stdout"), Strings{"done"});
}

TEST_F(PluginBackgroundTest, inputWhichIsNotReadDoesNoHarm) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        local big = string.rep('x', 8 * 1024 * 1024)
        xoj.process.run{ argv = {'true'}, input = big, onDone = function(r) report('true', r.code) end }
        xoj.process.run{ argv = {'sh', '-c', 'exec <&-; sleep 0.2; printf ok'}, input = big,
                         onDone = function(r) report('closed', r.code, r.stdout) end })LUA");
    ASSERT_TRUE(reports(p, 2));
    const Strings out = p.output();
    EXPECT_EQ(countOf(out, "true 0"), 1U);
    EXPECT_EQ(countOf(out, "closed 0 ok"), 1U);
}

TEST_F(PluginBackgroundTest, aProgramWhichDoesNotReadItsInputDoesNotStopTheWindow) {
    NEEDS_SH();
    // 1 MiB is far more than a pipe holds. If writing it waited, the timer could not tick before the program ends
    auto& p = load(R"LUA(
        local process = xoj.process.run{ argv = {'sh', '-c', 'exec sleep 5'}, input = string.rep('x', 1024 * 1024),
                                         onDone = function() report('ended') end }
        local ticks = 0
        xoj.timer(50, function(timer)
            ticks = ticks + 1
            if ticks == 3 then report('ticking') process:cancel() timer:remove() end
        end))LUA");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Strings{"ticking"});
}

TEST_F(PluginBackgroundTest, inputArrivesWholeAtAProgramWhichReadsItLate) {
    NEEDS_SH();
    EXPECT_EQ(sh("sleep 0.3; wc -c | tr -d ' \\n'", "r.stdout", "input = string.rep('x', 1024 * 1024), "),
              Strings{"1048576"});
}

TEST_F(PluginBackgroundTest, aProgramWhichClosesItsOutputIsWaitedFor) {
    NEEDS_SH();
    EXPECT_EQ(sh("exec >&- 2>&-; sleep 0.3; exit 7", "r.code"), Strings{"7"});
}

TEST_F(PluginBackgroundTest, whatAProgramLeavesBehindDoesNotHoldUpOnDone) {
    NEEDS_SH();
    EXPECT_EQ(sh("sleep 5 & printf done", "r.code, r.stdout"), Strings{"0 done"});
}

TEST_F(PluginBackgroundTest, cancelKillsTheProgramAndWhatItStarted) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        local process = xoj.process.run{
            argv = {'sh', '-c', 'echo $$ > own; sleep 60 & echo $! > child; wait'},
            onDone = function() report('done') end }
        function stop() process:cancel() process:cancel() end)LUA");
    ASSERT_TRUE(waitFor([&] { return readPid(p.dir / "own") > 0 && readPid(p.dir / "child") > 0; }));
    const long own = readPid(p.dir / "own");
    const long child = readPid(p.dir / "child");
    ASSERT_TRUE(isAlive(own));
    ASSERT_TRUE(isAlive(child));
    EXPECT_TRUE(p.call("stop"));
    EXPECT_TRUE(waitFor([&] { return !isAlive(own) && !isAlive(child); }));
    runMainLoop(200);
    EXPECT_TRUE(p.output().empty());
}

TEST_F(PluginBackgroundTest, aPluginRunsAtMostEightProgramsAtOnce) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        local processes = {}
        for i = 1, 8 do processes[i] = xoj.process.run{ argv = {'sleep', '60'} } end
        local ok, e = pcall(xoj.process.run, { argv = {'true'} })
        report(ok, e:match('at most 8'))
        processes[1]:cancel()
        report((pcall(xoj.process.run, { argv = {'true'} }))))LUA");
    EXPECT_EQ(p.output(), (Strings{"false at most 8", "true"}));
}

TEST_F(PluginBackgroundTest, onDoneWaitsForTheBlockToEnd) {
    NEEDS_SH();
    control->block("job");
    auto& p = load(R"LUA(xoj.process.run{ argv = {'true'}, onDone = function(r) report('done') end })LUA");
    runMainLoop(300);
    EXPECT_TRUE(p.output().empty());
    control->unblock("job");
    EXPECT_TRUE(reports(p, 1));
}

TEST_F(PluginBackgroundTest, whatOnDoneChangesIsAnUndoStepOfThePlugin) {
    NEEDS_SH();
    auto& p = load(R"LUA(
        xoj.events.on("pagesEdited", function(c) report('[' .. c.origin .. ']') end)
        xoj.process.run{ argv = {'true'}, onDone = function()
            app.addStrokes{strokes = {{x = {1, 2}, y = {1, 2}}}, allowUndoRedoAction = 'grouped'}
        end })LUA");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Strings{"[test]"});
    EXPECT_TRUE(canUndo());
}

TEST_F(PluginBackgroundTest, anErrorInOnDoneIsReported) {
    NEEDS_SH();
    load(R"LUA(xoj.process.run{ argv = {'true'}, onDone = function() error('broken') end })LUA");
    EXPECT_TRUE(waitFor([] { return messageDialogs().size() == 1U; }));
}

// ---------------------------------------------------------------- toasts

class PluginToastTest: public PluginBackgroundTest {
protected:
    Strings shown() {
        pump();
        return toastTexts(window->getToastOverlay());
    }
};

TEST_F(PluginToastTest, theTextIsPlain) {
    run("xoj.toast('<b>a &amp; b</b>')");
    EXPECT_EQ(shown(), Strings{"<b>a &amp; b</b>"});
}

TEST_F(PluginToastTest, aPluginHasOneToastWhichTakesTheNewText) {
    run("for i = 1, 100 do xoj.toast('number ' .. i) end");
    EXPECT_EQ(shown(), Strings{"number 100"});
    auto& other = load("xoj.toast('other')");
    static_cast<void>(other);
    EXPECT_EQ(shown(), Strings{"number 100"}) << "the second plugin's toast waits its turn";
}

TEST_F(PluginToastTest, aLongTextIsCutAndAnEmptyOneRefused) {
    EXPECT_EQ(run(R"LUA(
        xoj.toast(string.rep('é', 500))
        report((pcall(xoj.toast, '')), (pcall(xoj.toast))))LUA"),
              Strings{"false false"});
    const Strings texts = shown();
    ASSERT_EQ(texts.size(), 1U);
    EXPECT_EQ(g_utf8_strlen(texts.front().c_str(), -1), 201) << texts.front();
}

TEST_F(PluginToastTest, aLongTextIsReadToItsEnd) {
    // The second text goes into the toast of the first one
    auto& p = load("function lines() xoj.toast('a\\nb\\nc\\nd\\ne\\nf\\ng') end\n"
                   "function long() xoj.toast('The export could not be written because the folder is gone') end");
    ASSERT_TRUE(p.call("lines"));
    Strings texts = shown();
    ASSERT_EQ(texts.size(), 1U);
    EXPECT_EQ(texts.front(), "a\nb\nc\nd\ne\u2026") << "not as high as the window";

    ASSERT_TRUE(p.call("long"));
    GtkWidget* label = nullptr;
    const std::function<void(GtkWidget*)> find = [&](GtkWidget* w) {
        if (GTK_IS_LABEL(w) && std::string_view(gtk_label_get_text(GTK_LABEL(w))).starts_with("The export")) {
            label = w;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
            find(c);
        }
    };
    pump();
    find(GTK_WIDGET(window->getToastOverlay()));
    ASSERT_NE(label, nullptr) << "the toast takes the new text";
    EXPECT_TRUE(gtk_label_get_wrap(GTK_LABEL(label)));
    EXPECT_EQ(gtk_label_get_ellipsize(GTK_LABEL(label)), PANGO_ELLIPSIZE_NONE);
}

TEST_F(PluginToastTest, aTextWhichIsNotUtf8IsShownAnyway) {
    run("xoj.toast('a\\255b')");
    const Strings texts = shown();
    ASSERT_EQ(texts.size(), 1U);
    EXPECT_TRUE(g_utf8_validate(texts.front().c_str(), -1, nullptr));
}

// ---------------------------------------------------------------- the end of a plugin

/// A plugin which has a timer and a program which never ends
const char* const RUNNING = R"LUA(
report('loaded')
xoj.timer(50, function() report('tick') end)
xoj.process.run{ argv = {'sh', '-c', 'echo $$ > ' .. resultFile .. '.pid; exec sleep 60'},
                 onDone = function() report('done') end }
)LUA";

class PluginBackgroundLifeTest: public InstalledPluginTest {
protected:
    void SetUp() override { destroyMessageDialogs(); }

    fs::path pidFile() const { return result.string() + ".pid"; }
    long waitForPid() {
        EXPECT_TRUE(waitFor([&] { return readPid(pidFile()) > 0; }));
        return readPid(pidFile());
    }
    /// The script may only write into files which are removed
    void startRunning(const std::string& script = RUNNING) {
        install(script);
        files.push_back(pidFile());
    }
    bool ticks() {
        const size_t before = countOf(output(), "tick");
        return waitFor([&] { return countOf(output(), "tick") > before; });
    }
    bool isQuiet() {
        const size_t before = output().size();
        runMainLoop(200);
        return output().size() == before;
    }
    PluginController& plugins() const { return *control->getPluginController(); }
};

TEST_F(PluginBackgroundLifeTest, switchingOffEndsTimersAndProcesses) {
    NEEDS_SH();
    startRunning();
    const long pid = waitForPid();
    ASSERT_TRUE(ticks());
    plugins().setOn("calltest", false);
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); })) << pid;
    EXPECT_TRUE(isQuiet());
    EXPECT_EQ(countOf(output(), "done"), 0U);
}

TEST_F(PluginBackgroundLifeTest, reloadingEndsThemAndStartsNewOnes) {
    NEEDS_SH();
    startRunning();
    const long pid = waitForPid();
    fs::remove(pidFile());
    plugins().reload("calltest");
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); }));
    const long second = waitForPid();
    EXPECT_NE(second, pid);
    EXPECT_TRUE(isAlive(second));
    EXPECT_EQ(countOf(output(), "loaded"), 2U);
    EXPECT_TRUE(ticks());
}

TEST_F(PluginBackgroundLifeTest, aCallbackCanReloadOrSwitchOffItsPlugin) {
    NEEDS_SH();
    startRunning(R"LUA(
report('loaded')
xoj.process.run{ argv = {'sh', '-c', 'echo $$ > ' .. resultFile .. '.pid; exec sleep 60'} }
xoj.timer(50, function()
    local f = io.open(resultFile .. '.again')
    if f then f:close() report('disable') xoj.plugin.disable() return end
    io.open(resultFile .. '.again', 'w'):close()
    report('reload')
    xoj.plugin.reload()
end)
)LUA");
    files.push_back(result.string() + ".again");
    ASSERT_TRUE(waitFor([&] { return countOf(output(), "disable") == 1; }));
    EXPECT_EQ(countOf(output(), "loaded"), 2U);
    EXPECT_TRUE(waitFor([&] { return !plugins().isOn("calltest"); }));
    EXPECT_TRUE(isQuiet());
    EXPECT_TRUE(waitFor([&] { return !isAlive(readPid(pidFile())); }));
}

TEST_F(PluginBackgroundLifeTest, noTimerComesAfterThePluginAskedToEnd) {
    // The second timer is due while the first one still runs, before the plugin can be unloaded
    startRunning(R"LUA(
xoj.timer(50, function()
    local from = os.clock()
    while os.clock() - from < 0.12 do end
    report('ask')
    xoj.plugin.disable()
end)
xoj.timer(60, function() report('other') end)
)LUA");
    ASSERT_TRUE(waitFor([&] { return countOf(output(), "ask") == 1; }));
    runMainLoop(200);
    EXPECT_EQ(output().back(), "ask");
}

TEST_F(PluginBackgroundLifeTest, onDoneCanReloadItsPlugin) {
    NEEDS_SH();
    startRunning(R"LUA(
report('loaded')
local f = io.open(resultFile .. '.pid')
if f then f:close() return end
io.open(resultFile .. '.pid', 'w'):close()
xoj.process.run{ argv = {'true'}, onDone = function() xoj.plugin.reload() end }
)LUA");
    EXPECT_TRUE(waitFor([&] { return countOf(output(), "loaded") == 2; }));
    EXPECT_TRUE(isQuiet());
}

TEST_F(PluginBackgroundLifeTest, closingTheWindowEndsThem) {
    NEEDS_SH();
    startRunning();
    const long pid = waitForPid();
    ASSERT_TRUE(ticks());
    tearDown();
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); }));
    EXPECT_TRUE(isQuiet());
}

TEST_F(PluginBackgroundLifeTest, quittingEndsThemBeforeTheApplicationIsGone) {
    NEEDS_SH();
    startRunning();
    const long pid = waitForPid();
    ASSERT_TRUE(ticks());
    control->quit();
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); }));
    EXPECT_TRUE(isQuiet());
    EXPECT_EQ(countOf(output(), "done"), 0U);
}

}  // namespace

#endif
