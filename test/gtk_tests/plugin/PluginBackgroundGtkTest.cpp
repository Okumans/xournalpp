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

#include "control/Control.h"
#include "gui/inputdevices/InputContext.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/widgets/XournalWidget.h"
#include "plugin/PluginController.h"
#include "undo/UndoRedoHandler.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "Talker.h"
#include "ToastTexts.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using Strings = std::vector<std::string>;
using xoj::test::isAlive;
using xoj::test::readPid;
using xoj::test::runMainLoop;
using xoj::test::talkerInLua;
using xoj::test::toastTexts;
using xoj::test::waitFor;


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

    /// Loads a script which finds the program of the tests in `talker`
    TestPlugin& withTalker(const std::string& script) { return load(talkerInLua() + script); }

    /// Runs the program of the tests with these arguments and returns what onDone reported, with the Lua expression
    Strings talk(const std::string& arguments, const std::string& report, const std::string& options = "") {
        TestPlugin& p = withTalker("xoj.process.run{ argv = {talker, " + arguments + "}, " + options +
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
    EXPECT_EQ(talk("'print', 'out', 'eprint', 'err', 'exit', '3'",
                   "r.code, r.signal, r.stdout, r.stderr, r.stdoutTruncated, r.stderrTruncated"),
              Strings{"3 nil out err false false"});
}

TEST_F(PluginBackgroundTest, onDoneGetsTheSignalWhichEndedTheProgram) {
#ifdef _WIN32
    GTEST_SKIP() << "Windows has no signals";
#endif
    EXPECT_EQ(talk("'die'", "r.code, r.signal"), Strings{"nil 15"});
}

TEST_F(PluginBackgroundTest, argumentsReachTheProgramAsTheyAre) {
    EXPECT_EQ(talk("'args', '$HOME; true', 'a b', 'q\"uo\\\\te'", "r.stdout"), Strings{"$HOME; true|a b|q\"uo\\te|"});
}

TEST_F(PluginBackgroundTest, anEmptyArgumentReachesTheProgram) {
#ifdef _WIN32
    GTEST_SKIP() << "GLib loses an empty argument on Windows";
#endif
    EXPECT_EQ(talk("'args', '', 'x'", "r.stdout"), Strings{"|x|"});
}

TEST_F(PluginBackgroundTest, aProgramWhichCannotBeStartedIsAnError) {
    EXPECT_EQ(run(talkerInLua() + R"LUA(
        local ok, e = pcall(xoj.process.run, { argv = {'no-such-program-xoj'} })
        report(ok, e:match('Could not start "no%-such%-program%-xoj"') ~= nil)
        ok, e = pcall(xoj.process.run, { argv = {talker}, cwd = 'no/such/folder' })
        report(ok, e:match('Could not start') ~= nil)
        for _, argv in ipairs{ {}, {1}, {'a\0b'}, 'ls' } do
            report((pcall(xoj.process.run, { argv = argv })))
        end
        report((pcall(xoj.process.run, { argv = {talker}, input = 1 })))
        report((pcall(xoj.process.run, { argv = {talker}, onDone = 'x' }))))LUA"),
              (Strings{"false true", "false true", "false", "false", "false", "false", "false", "false"}));
}

TEST_F(PluginBackgroundTest, theWorkingFolderIsThePluginsUnlessSaidOtherwise) {
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'cwd'}, onDone = function(r) report('own ' .. r.stdout) end }
        xoj.process.run{ argv = {talker, 'cwd'}, cwd = '..', onDone = function(r) report('up ' .. r.stdout) end })LUA");
    ASSERT_TRUE(reports(p, 2));
    for (const std::string& line: p.output()) {
        const bool own = line.starts_with("own ");
        const std::string folder = line.substr(line.find(' ') + 1);
        EXPECT_TRUE(fs::equivalent(fs::path(std::u8string(folder.begin(), folder.end())),
                                   own ? p.dir : p.dir.parent_path()))
                << line;
    }
}

TEST_F(PluginBackgroundTest, theFirstFourMiBOfEachOutputAreKept) {
    EXPECT_EQ(talk("'zeros', '10000000', 'ezeros', '10000000'",
                   "#r.stdout, #r.stderr, r.stdoutTruncated, r.stderrTruncated, r.code"),
              Strings{"4194304 4194304 true true 0"});
}

TEST_F(PluginBackgroundTest, outputWhichIsNotUtf8ComesAsItIs) {
    EXPECT_EQ(talk("'hex', 'ff0078'", "#r.stdout, r.stdout:byte(1, -1)"), Strings{"3 255 0 120"});
}

TEST_F(PluginBackgroundTest, inputIsWrittenToTheProgramAndClosed) {
    EXPECT_EQ(talk("'echo'", "r.stdout", "input = 'hello', "), Strings{"hello"});
}

TEST_F(PluginBackgroundTest, withoutInputTheProgramsInputIsEmpty) {
    EXPECT_EQ(talk("'echo', 'print', 'done'", "r.stdout"), Strings{"done"});
}

TEST_F(PluginBackgroundTest, inputWhichIsNotReadDoesNoHarm) {
    auto& p = withTalker(R"LUA(
        local big = string.rep('x', 8 * 1024 * 1024)
        xoj.process.run{ argv = {talker}, input = big, onDone = function(r) report('true', r.code) end }
        xoj.process.run{ argv = {talker, 'close-input', 'sleep', '200', 'print', 'ok'}, input = big,
                         onDone = function(r) report('closed', r.code, r.stdout) end })LUA");
    ASSERT_TRUE(reports(p, 2));
    const Strings out = p.output();
    EXPECT_EQ(countOf(out, "true 0"), 1U);
    EXPECT_EQ(countOf(out, "closed 0 ok"), 1U);
}

TEST_F(PluginBackgroundTest, aProgramWhichDoesNotReadItsInputDoesNotStopTheWindow) {
    // 1 MiB is far more than a pipe holds. If writing it waited, the timer could not tick before the program ends
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'sleep', '5000'}, input = string.rep('x', 1024 * 1024),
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
    EXPECT_EQ(talk("'sleep', '300', 'count'", "r.stdout", "input = string.rep('x', 1024 * 1024), "),
              Strings{"1048576"});
}

TEST_F(PluginBackgroundTest, aProgramWhichClosesItsOutputIsWaitedFor) {
    EXPECT_EQ(talk("'close-output', 'sleep', '300', 'exit', '7'", "r.code"), Strings{"7"});
}

TEST_F(PluginBackgroundTest, whatAProgramLeavesBehindDoesNotHoldUpOnDoneAndGoesOn) {
    auto& p = withTalker(R"LUA(
        xoj.process.run{ argv = {talker, 'spawn', 'child', '5000', 'print', 'done'},
                         onDone = function(r) report(r.code, r.stdout) end })LUA");
    ASSERT_TRUE(reports(p, 1, 4)) << "before what was left behind ends";
    EXPECT_EQ(p.output(), Strings{"0 done"});
    const long child = readPid(p.dir / "child");
    runMainLoop(200);
    EXPECT_TRUE(isAlive(child)) << "a viewer, for example, stays open";
    xoj::test::endProgram(child);
}

TEST_F(PluginBackgroundTest, cancelKillsTheProgramAndWhatItStarted) {
    auto& p = withTalker(R"LUA(
        local process = xoj.process.run{ argv = {talker, 'pid', 'own', 'spawn', 'child', '60000', 'wait'},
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
    auto& p = withTalker(R"LUA(
        local processes = {}
        for i = 1, 8 do processes[i] = xoj.process.run{ argv = {talker, 'sleep', '60000'} } end
        local ok, e = pcall(xoj.process.run, { argv = {talker} })
        report(ok, e:match('at most 8'))
        processes[1]:cancel()
        report((pcall(xoj.process.run, { argv = {talker} }))))LUA");
    EXPECT_EQ(p.output(), (Strings{"false at most 8", "true"}));
}

TEST_F(PluginBackgroundTest, programsWhichStayOpenDoNotHoldUpReadingFiles) {
    // On Windows GIO would read each pipe in the pool which also reads files: this needs threads of our own there
    auto& p = withTalker(R"LUA(
        for i = 1, 8 do xoj.process.run{ argv = {talker, 'sleep', '60000'} } end
        report('started'))LUA");
    ASSERT_TRUE(reports(p, 1));
    xoj::util::GObjectSPtr<GFile> file(g_file_new_for_path((p.dir / "main.lua").string().c_str()), xoj::util::adopt);
    bool read = false;
    g_file_load_contents_async(
            file.get(), nullptr, +[](GObject*, GAsyncResult*, gpointer flag) { *static_cast<bool*>(flag) = true; },
            &read);
    EXPECT_TRUE(waitFor([&] { return read; }, 5));
}

TEST_F(PluginBackgroundTest, onDoneWaitsForTheBlockToEnd) {
    control->block("job");
    auto& p = withTalker(R"LUA(xoj.process.run{ argv = {talker}, onDone = function(r) report('done') end })LUA");
    runMainLoop(300);
    EXPECT_TRUE(p.output().empty());
    control->unblock("job");
    EXPECT_TRUE(reports(p, 1));
}

TEST_F(PluginBackgroundTest, aProgramCancelledWhileItsOnDoneWaitsIsSilent) {
    // Both wait for the block to end; whichever is told first cancels the other
    control->block("job");
    auto& p = withTalker(R"LUA(
        local first, second
        first = xoj.process.run{ argv = {talker}, onDone = function() report('told') second:cancel() end }
        second = xoj.process.run{ argv = {talker}, onDone = function() report('told') first:cancel() end })LUA");
    runMainLoop(500);
    control->unblock("job");
    ASSERT_TRUE(reports(p, 1));
    runMainLoop(300);
    EXPECT_EQ(p.output(), Strings{"told"});
}

TEST_F(PluginBackgroundTest, whatOnDoneChangesIsAnUndoStepOfThePlugin) {
    auto& p = withTalker(R"LUA(
        xoj.events.on("pagesEdited", function(c) report('[' .. c.origin .. ']') end)
        xoj.process.run{ argv = {talker}, onDone = function()
            app.addStrokes{strokes = {{x = {1, 2}, y = {1, 2}}}, allowUndoRedoAction = 'grouped'}
        end })LUA");
    ASSERT_TRUE(reports(p, 1));
    EXPECT_EQ(p.output(), Strings{"[test]"});
    EXPECT_TRUE(canUndo());
}

TEST_F(PluginBackgroundTest, anErrorInOnDoneIsReported) {
    withTalker(R"LUA(xoj.process.run{ argv = {talker}, onDone = function() error('broken') end })LUA");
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
xoj.process.run{ argv = {talker, 'pid', resultFile .. '.pid', 'sleep', '60000'},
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
        install(talkerInLua() + script);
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
    startRunning();
    const long pid = waitForPid();
    ASSERT_TRUE(ticks());
    plugins().setOn("calltest", false);
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); })) << pid;
    EXPECT_TRUE(isQuiet());
    EXPECT_EQ(countOf(output(), "done"), 0U);
}

TEST_F(PluginBackgroundLifeTest, reloadingEndsThemAndStartsNewOnes) {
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
    startRunning(R"LUA(
report('loaded')
xoj.process.run{ argv = {talker, 'pid', resultFile .. '.pid', 'sleep', '60000'} }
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
    startRunning(R"LUA(
report('loaded')
local f = io.open(resultFile .. '.pid')
if f then f:close() return end
io.open(resultFile .. '.pid', 'w'):close()
xoj.process.run{ argv = {talker}, onDone = function() xoj.plugin.reload() end }
)LUA");
    EXPECT_TRUE(waitFor([&] { return countOf(output(), "loaded") == 2; }));
    EXPECT_TRUE(isQuiet());
}

TEST_F(PluginBackgroundLifeTest, closingTheWindowEndsThem) {
    startRunning();
    const long pid = waitForPid();
    ASSERT_TRUE(ticks());
    tearDown();
    EXPECT_TRUE(waitFor([&] { return !isAlive(pid); }));
    EXPECT_TRUE(isQuiet());
}

TEST_F(PluginBackgroundLifeTest, quittingEndsThemBeforeTheApplicationIsGone) {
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
