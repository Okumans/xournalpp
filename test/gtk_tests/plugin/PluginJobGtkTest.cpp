/*
 * Xournal++
 *
 * Jobs of a plugin inside of the application: what belongs to a call is there in each slice and nowhere else, and
 * nothing is left when the plugin goes. How a job is cut, waits and ends: ScriptJobTest
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/Control.h"
#include "gui/form/Field.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "plugin/PluginPermissions.h"
#include "plugin/ScriptJob.h"

#include "InstalledPluginFixture.h"
#include "LuaApiFixture.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

#include "plugin/api/Common.h"

namespace {

using xoj::plugin::PluginCallScope;
using xoj::plugin::ScriptJob;
using End = ScriptJob::End;
using Strings = std::vector<std::string>;

/// Pauses at every look
constexpr ScriptJob::Limits EACH_LOOK{.slice = std::chrono::milliseconds(0)};

/// Another plugin, which may do everything
const Plugin* onlooker = nullptr;

/// What belongs to a call of the script, as text
std::string stateOf(const Plugin& plugin) {
    const Control* control = plugin.getControl();
    return std::string(plugin.isRunning() ? "running " : "") + (plugin.isReadOnly() ? "read-only " : "") +
           (plugin.isChecking() ? "checking " : "") + (PluginCallScope::isUserCallActive(control) ? "user " : "") +
           (PluginCallScope::canEditDocument(control, plugin) ? "may edit" : "may not edit") +
           // Called by a script which may not edit, another one may not either
           (onlooker && !PluginCallScope::canEditDocument(control, *onlooker) ? ", nor others" : "");
}

struct Job {
    std::optional<End> end;
    std::string message;
    int told = 0;

    /// Starts the global function `name` of the script
    bool start(Plugin& plugin, const char* name, PluginJob how = {}) {
        lua_State* L = plugin.getLuaState();
        if (L) {  // Otherwise the plugin was unloaded, and refuses
            lua_getglobal(L, name);
            how.run = std::make_shared<LuaFunction>(plugin, L);
        }
        how.done = [this, more = std::move(how.done)](End e, const std::string& text) {
            end = e;
            message = text;
            ++told;
            if (more) {
                more(e, text);
            }
        };
        return plugin.startJob(std::move(how));
    }
};

/// Functions as the library has them, for the script of `plugin`
void addTestFunctions(Plugin& plugin) {
    lua_State* L = plugin.getLuaState();
    const auto add = [L](const char* name, lua_CFunction function) {
        pushGuarded(L, function);
        lua_setglobal(L, name);
    };
    add("state", [](lua_State* L) {
        lua_pushstring(L, stateOf(*Plugin::getPluginFromLua(L)).c_str());
        return 1;
    });
    // Nobody wakes it
    add("wait", [](lua_State* L) { return ScriptJob::wait(L, "wait", [](const ScriptJob::Wake&) {}, {}); });
    add("throwAfterPause", [](lua_State* L) {
        return ScriptJob::wait(
                L, "throwAfterPause", [](const ScriptJob::Wake& wake) { wake(); },
                [](lua_State*) -> int { throw std::runtime_error("the file cannot be read"); });
    });
}

class PluginJobTest: public LuaApiTest {
protected:
    Plugin& loadJob(const std::string& script, const std::string& ini = "") {
        test = &load(script, ini);
        addTestFunctions(test->get());
        return test->get();
    }
    /// Until the job has ended, for an iteration of the main loop each
    void drive(const std::function<void()>& between = {}) {
        while (!job.end) {
            g_main_context_iteration(nullptr, true);
            if (between && !job.end) {
                between();
            }
        }
    }
    TestPlugin* test = nullptr;
    Job job;
};

TEST_F(PluginJobTest, theStateOfACallIsThereInEachSliceAndNotBetween) {
    Plugin& plugin = loadJob(R"LUA(
        states = {}
        function work(n)
            for i = 1, n do local s = state() states[s] = (states[s] or 0) + 1 end
            for s, count in pairs(states) do report(s, count) end
        end
        function other() others = others or state() end
        function tellOthers() report('others', others) end)LUA",
                             "permissions=files\n");
    onlooker = &load("").get();
    const std::string outside = stateOf(plugin);
    EXPECT_EQ(outside, "may not edit");
    ASSERT_TRUE(job.start(plugin, "work",
                          {.arguments =
                                   [](lua_State* L) {
                                       lua_pushinteger(L, 300);
                                       return 1;
                                   },
                           .limits = EACH_LOOK}));
    int between = 0;
    drive([&]() {
        ++between;
        ASSERT_EQ(stateOf(plugin), outside);
        // Another function of the script has its own
        ASSERT_TRUE(plugin.call("other"));
    });
    EXPECT_GT(between, 300);
    EXPECT_EQ(*job.end, End::DONE) << job.message;
    plugin.call("tellOthers");
    EXPECT_EQ(test->output(),
              (Strings{"running read-only may not edit, nor others 300", "others running user may edit"}));
    EXPECT_FALSE(plugin.hasJob());
    onlooker = nullptr;
}

TEST_F(PluginJobTest, whatAJobChangesIsAChangeOfThePlugin) {
    Plugin& plugin = loadJob(R"LUA(
        xoj.events.on('pagesEdited', function(change) report('[' .. change.origin .. ']') end)
        function work()
            for i = 1, 50 do state() end
            xoj.document.edit('Draw', function()
                xoj.document.currentPage().layerInUse:insert{ kind = 'stroke', points = { {x = 1, y = 1}, {x = 9, y = 9} } }
            end)
        end)LUA");
    pump();
    ASSERT_TRUE(job.start(plugin, "work", {.readOnly = false, .limits = EACH_LOOK}));
    drive();
    EXPECT_EQ(*job.end, End::DONE) << job.message;
    pump();
    EXPECT_EQ(test->output(), Strings{"[test]"});
}

TEST_F(PluginJobTest, theWindowWorksBetweenTheSlices) {
    Plugin& plugin = loadJob("function work() for i = 1, 200 do state() end end");
    struct Counts {
        int drawn = 0;
    } counts;
    // As drawing, which is always due
    const guint source = g_idle_add_full(
            GDK_PRIORITY_REDRAW,
            +[](gpointer c) -> gboolean {
                ++static_cast<Counts*>(c)->drawn;
                return G_SOURCE_CONTINUE;
            },
            &counts, nullptr);
    ASSERT_TRUE(job.start(plugin, "work", {.limits = EACH_LOOK}));
    for (int i = 0; i < 50; ++i) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(source);
    EXPECT_FALSE(job.end) << "the job came before the drawing";
    EXPECT_GE(counts.drawn, 40);
    drive();
}

TEST_F(PluginJobTest, thereIsOneJobAtATimeAndTheNextCanStartWhenItIsTold) {
    Plugin& plugin = loadJob("function work() for i = 1, 20 do state() end report('worked') end");
    Job second;
    PluginJob how;
    how.done = [&](End, const std::string&) { EXPECT_TRUE(second.start(plugin, "work")); };
    ASSERT_TRUE(job.start(plugin, "work", std::move(how)));
    EXPECT_FALSE(second.start(plugin, "work"));
    pump();
    EXPECT_EQ(job.told, 1);
    EXPECT_EQ(second.told, 1);
    EXPECT_EQ(test->output(), (Strings{"worked", "worked"}));
}

TEST_F(PluginJobTest, theReasonOfAFailureIsASentence) {
    Plugin& plugin = loadJob(R"LUA(
        function breaks() throwAfterPause() end
        function takes() local t = {} while true do t[#t + 1] = { #t } end end
        function endless() while true do pcall(string.gsub, 'x', 'x', function() while true do end end) end end
        function answer() report('goes on') end)LUA",
                             "timeLimit=0.2\n");
    for (const auto& [name, end, message]:
         {std::tuple("breaks", End::FAILED, "the file cannot be read"),
          std::tuple("takes", End::TOO_MUCH_MEMORY, "The plugin needs more than 1 GiB of memory"),
          std::tuple("endless", End::TOO_LONG, "The script was stopped: it ran for more than 200 ms")}) {
        job = {};
        ASSERT_TRUE(job.start(plugin, name, {.limits = {.memory = 20 * 1024 * 1024}}));
        drive();
        EXPECT_EQ(*job.end, end) << name;
        EXPECT_EQ(job.message, message);
        EXPECT_TRUE(plugin.call("answer"));
    }
    EXPECT_EQ(test->output(), (Strings{"goes on", "goes on", "goes on"}));
}

TEST_F(PluginJobTest, onUnloadDoesNotMeetTheJob) {
    Plugin& plugin = loadJob(R"LUA(
        function work() n = 0 while true do n = n + 1 state() end end
        function onUnload() report('unload', state()) end)LUA");
    PluginJob how{.limits = EACH_LOOK};
    how.done = [&](End, const std::string&) {
        plugin.call("onUnload");  // The script can still be called: it is not gone yet
    };
    ASSERT_TRUE(job.start(plugin, "work", std::move(how)));
    for (int i = 0; i < 20; ++i) {
        g_main_context_iteration(nullptr, true);
    }
    ASSERT_FALSE(job.end);
    EXPECT_TRUE(plugin.unload());
    EXPECT_EQ(job.end, End::CANCELLED);
    EXPECT_EQ(job.told, 1);
    EXPECT_FALSE(plugin.hasJob());
    EXPECT_EQ(test->output(), (Strings{"unload running user may edit", "unload running may edit"}));
    EXPECT_FALSE(job.start(plugin, "work"));
    pump();  // Would not end if a slice were still asked for
}

TEST_F(PluginJobTest, aPluginWhichIsDestroyedLetsGoOfItsJobWithoutAWord) {
    Plugin& plugin = loadJob("function work() wait() end");
    const auto held = std::make_shared<int>();
    PluginJob how;
    how.done = [held](End, const std::string&) {};
    ASSERT_TRUE(job.start(plugin, "work", std::move(how)));
    pump();
    ASSERT_FALSE(job.end);
    EXPECT_EQ(held.use_count(), 2);
    plugins.clear();
    EXPECT_EQ(job.told, 0);
    EXPECT_EQ(held.use_count(), 1);
}

TEST_F(PluginJobTest, nothingIsLeftWhenTheApplicationCloses) {
    Plugin& plugin = loadJob("function work() while true do state() end end");
    ASSERT_TRUE(job.start(plugin, "work", {.limits = EACH_LOOK}));
    for (int i = 0; i < 20; ++i) {
        g_main_context_iteration(nullptr, true);
    }
    ASSERT_FALSE(job.end);
    plugin.stopBackgroundWork();  // As when the window closes
    EXPECT_EQ(job.end, End::CANCELLED);
    EXPECT_FALSE(job.start(plugin, "work"));
    pump();
}

class InstalledPluginJobTest: public InstalledPluginTest {
protected:
    PluginController& controller() const { return *control->getPluginController(); }
    Plugin& plugin() const { return const_cast<Plugin&>(*controller().find("calltest")); }
    void begin() {
        addTestFunctions(plugin());
        control->block("Working");
        PluginJob how{.limits = EACH_LOOK};
        how.done = [this](End, const std::string&) { control->unblock("Working"); };
        ASSERT_TRUE(job.start(plugin(), "work", std::move(how)));
        for (int i = 0; i < 20; ++i) {
            g_main_context_iteration(nullptr, true);
        }
        ASSERT_FALSE(job.end);
    }
    static constexpr const char* SCRIPT = R"LUA(
        report('loaded')
        function work() while true do state() end end
        function onUnload() report('unloaded') end)LUA";
    Job job;
};

/// It is the job which blocks the application: whoever waits for the end of the block would wait for ever
TEST_F(InstalledPluginJobTest, switchingThePluginOffEndsItsJob) {
    install(SCRIPT);
    begin();
    controller().setOn("calltest", false);
    EXPECT_TRUE(xoj::test::waitFor([&]() { return output().size() == 2; }));
    EXPECT_EQ(job.end, End::CANCELLED);
    EXPECT_FALSE(control->isBlocked());
    EXPECT_EQ(output(), (Lines{"loaded", "unloaded"}));
}

TEST_F(InstalledPluginJobTest, loadingThePluginAgainEndsItsJob) {
    install(SCRIPT);
    begin();
    controller().reload("calltest");
    EXPECT_TRUE(xoj::test::waitFor([&]() { return output().size() == 3; }));
    EXPECT_EQ(job.end, End::CANCELLED);
    EXPECT_EQ(output(), (Lines{"loaded", "unloaded", "loaded"}));
    EXPECT_FALSE(plugin().hasJob());
}

/// Without Control::quit(), which ends the background work first. The one who is told would find half a Control
TEST_F(InstalledPluginJobTest, theProgramCanEndInTheMiddle) {
    install(SCRIPT);
    begin();
    window.reset();
    control.reset();
    EXPECT_EQ(job.told, 0);
}

TEST_F(InstalledPluginJobTest, aValueCannotBeCheckedWhileAJobRuns) {
    install(R"LUA(
        xoj.settings.add{ title = 'S', fields = { { kind = 'text', id = 'name', label = 'Name', default = 'me',
            check = function(v) report('checked') if v == 'bad' then return 'No' end end } } }
        function work() while true do state() end end)LUA");
    const auto check = [this](const char* text) {
        const auto group = plugin().findGroupOf("name");
        return plugin().findRefusal(*group, *plugin().findField("name"), {std::string(text)});
    };
    EXPECT_EQ(check("bad"), "No");
    begin();
    EXPECT_EQ(check("good"), "The plugin is busy. Try it again in a moment");
    plugin().cancelJob();
    EXPECT_EQ(check("good"), "");
    EXPECT_EQ(output(), (Lines{"checked", "checked"}));
}

}  // namespace

#endif
