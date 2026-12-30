/*
 * Xournal++
 *
 * Plugins are switched on and off and loaded again while the program runs
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <set>
#include <string>

#include <gtest/gtest.h>

#include "control/ToolHandler.h"
#include "control/commands/CommandRegistry.h"
#include "control/commands/PlaceholderRegistry.h"
#include "control/settings/Settings.h"
#include "gui/menus/ContextMenuSection.h"
#include "gui/toolbarMenubar/AbstractToolItem.h"
#include "gui/toolbarMenubar/ToolMenuHandler.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/StringUtils.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"

#ifdef ENABLE_PLUGINS

namespace {

/// Adds a menu entry with an accelerator and a key of the canvas, a button and a text in the toolbar
const char* const EVERYTHING = R"LUA(
function initUi()
    app.registerUi{ menu = 'Old way', callback = 'old', accelerator = '<Control><Alt>F9', shortcut = 'j',
                    toolbarId = 'calltest' }
    app.registerPlaceholder('calltest-text', 'Calls')
    app.setPlaceholderValue('calltest-text', 'ready')
    xoj.commands.add{ id = 'new', label = 'New way', toolbar = true, run = function() report('new') end }
end
function old() report('old') end
)LUA";

class PluginLifeTest: public InstalledPluginTest {
protected:
    PluginController& plugins() const { return *control->getPluginController(); }

    /// The labels of the entries of all plugins in the menu, in their order
    Lines menuLabels() const {
        Lines labels;
        for (const auto& command: xoj::menu::collectMenuCommands(window->getMenuModel())) {
            if (command.detailedAction.rfind("win.cmd.", 0) == 0) {
                labels.push_back(command.label);
            }
        }
        return labels;
    }

    Lines commandIds() const {
        Lines ids;
        for (const Command* command: control->getCommands().getCommands()) {
            ids.push_back(command->spec.id);
        }
        return ids;
    }

    bool hasToolItem(const std::string& id) const {
        const auto& items = window->getToolMenuHandler()->getToolItems();
        return std::any_of(items.begin(), items.end(), [&](const auto& i) { return i->getId() == id; });
    }

    /// Runs the command of a plugin as its menu entry does
    void run(const std::string& id) {
        EXPECT_TRUE(control->getCommands().run(id)) << id;
        pump();
    }

    fs::path folderOf(const std::string& name) const { return Util::getConfigSubfolder("plugins") / name; }
    void rewrite(const std::string& name, const std::string& script) {
        std::ofstream(folderOf(name) / "main.lua") << "local resultFile = [==[" << result.string() << "]==]\n"
                                                   << "function report(text)\n"
                                                   << "  local f = assert(io.open(resultFile, 'a'))\n"
                                                   << "  f:write(tostring(text), '\\n')\n"
                                                   << "  f:close()\n"
                                                   << "end\n"
                                                   << script;
    }
};

TEST_F(PluginLifeTest, switchingOffTakesEverythingAndOnBringsItBack) {
    install(EVERYTHING);
    const Lines ids = commandIds();
    ASSERT_EQ(ids.size(), 2U);
    ASSERT_TRUE(hasToolItem("Plugin::calltest-text"));
    ASSERT_TRUE(hasToolItem("Plugin::calltest"));

    auto manager = PluginManagerDriver(control.get());
    manager.setOn("calltest", false);
    EXPECT_EQ(commandIds(), Lines{});
    EXPECT_EQ(menuLabels(), Lines{});
    EXPECT_FALSE(hasToolItem("Plugin::calltest-text"));
    EXPECT_FALSE(hasToolItem("Plugin::calltest"));
    EXPECT_EQ(actionsFor("<Control><Alt>F9"), Lines{});
    pressKey(GDK_KEY_j);
    EXPECT_EQ(output(), Lines{});
    EXPECT_TRUE(control->getPlaceholders().getPlaceholders().empty());

    manager.setOn("calltest", true);
    EXPECT_EQ(commandIds(), ids);
    EXPECT_EQ(menuLabels(), (Lines{"Old way", "New way"}));
    EXPECT_TRUE(hasToolItem("Plugin::calltest-text"));
    EXPECT_TRUE(pressKey(GDK_KEY_j));
    EXPECT_EQ(output(), Lines{"old"});
}

TEST_F(PluginLifeTest, reloadRunsWhatTheFolderHasNow) {
    install("function initUi() app.registerUi{ menu = 'Before', callback = 'x' } end");
    rewrite("calltest", "function initUi() app.registerUi{ menu = 'After', callback = 'x' } report('loaded') end");
    plugins().reload("calltest");
    pump();
    EXPECT_EQ(menuLabels(), Lines{"After"});
    EXPECT_EQ(output(), Lines{"loaded"});
}

/// GTK and the registry decide by the order who gets a shared key
TEST_F(PluginLifeTest, aReloadedPluginKeepsItsPlace) {
    addPlugin("a", R"LUA(
function initUi()
    app.registerUi{ menu = 'a new', callback = 'run', accelerator = '<Control>n', shortcut = 'j' }
    app.registerUi{ menu = 'a key', callback = 'run', accelerator = '<Control><Alt>F9' }
    app.registerUi{ menu = 'a undo', callback = 'run', accelerator = '<Control>z' }
end
function run() report('a') end)LUA");
    addPlugin("b", R"LUA(
function initUi()
    app.registerUi{ menu = 'b new', callback = 'run', accelerator = '<Control><Alt>F9', shortcut = 'j' }
    app.registerUi{ menu = 'b undo', callback = 'run', accelerator = '<Control>n' }
end
function run() report('b') end)LUA");
    start();
    const Lines nkeys = actionsFor("<Control>n");
    const Lines f9 = actionsFor("<Control><Alt>F9");
    const Lines undo = actionsFor("<Control>z");
    const Lines menu = menuLabels();
    const Lines ids = commandIds();

    for (const char* id: {"a", "b", "a"}) {
        plugins().reload(id);
        pump();
        EXPECT_EQ(actionsFor("<Control>n"), nkeys) << id;
        EXPECT_EQ(actionsFor("<Control><Alt>F9"), f9) << id;
        EXPECT_EQ(actionsFor("<Control>z"), undo) << id;
        EXPECT_EQ(menuLabels(), menu) << id;
        EXPECT_EQ(commandIds(), ids) << id;
    }
    EXPECT_TRUE(pressKey(GDK_KEY_j));
    EXPECT_EQ(output(), Lines{"a"});

    // The same after it was off for a while
    plugins().setOn("a", false);
    plugins().setOn("a", true);
    pump();
    EXPECT_EQ(actionsFor("<Control>n"), nkeys);
    EXPECT_EQ(menuLabels(), menu);
}

TEST_F(PluginLifeTest, aCommandAddedLaterStaysBehindTheMenu) {
    addPlugin("a",
              "function initUi() xoj.commands.add{ id = 'more', label = 'More', run = function()\n"
              "  xoj.commands.add{ id = 'late', label = 'late', accelerator = '<Control>n', run = function() end }\n"
              "end } end");
    addPlugin("b", "function initUi() app.registerUi{ menu = 'b', callback = 'x', accelerator = '<Control>n' } end");
    start();
    run("a.more");
    const Lines order = actionsFor("<Control>n");
    ASSERT_EQ(order.size(), 3U);
    EXPECT_EQ(order.back(), control->getCommands().find("a.late")->action);
    plugins().reload("b");
    pump();
    EXPECT_EQ(actionsFor("<Control>n"), order);
}

TEST_F(PluginLifeTest, whileAJobRunsNothingIsSwitched) {
    install("function initUi() end\nfunction onUnload() report('unloaded') end");
    control->block("Working");
    plugins().setOn("calltest", false);
    pump();
    EXPECT_EQ(output(), Lines{});
    control->unblock("Working");
    pump();
    EXPECT_EQ(output(), Lines{"unloaded"});
}

TEST_F(PluginLifeTest, onUnloadRunsAndAnErrorInItDoesNotStopTheUnloading) {
    addPlugin("broken", "function initUi() app.registerUi{ menu = 'B', callback = 'x' } end\n"
                        "function onUnload() report('broken') error('no') end");
    addPlugin("endless", "function initUi() app.registerUi{ menu = 'E', callback = 'x' } end\n"
                         "function onUnload() report('endless') while true do end end");
    addPlugin("fine", "function onUnload() report('fine') end");
    start();
    for (const char* id: {"broken", "endless", "fine"}) {
        const gint64 start = g_get_monotonic_time();
        plugins().setOn(id, false);
        pump();
        EXPECT_LT(g_get_monotonic_time() - start, 3 * G_USEC_PER_SEC) << id;
    }
    EXPECT_EQ(output(), (Lines{"broken", "endless", "fine"}));
    EXPECT_EQ(menuLabels(), Lines{});
    destroyMessageDialogs();
}

TEST_F(PluginLifeTest, aPluginSwitchesItselfOffOnceItsCallHasReturned) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'off', label = 'Off', run = function()
    report('before')
    xoj.plugin.disable()
    report('after')
end } end
function onUnload() report('unloaded') end)LUA");
    run("calltest.off");
    EXPECT_EQ(output(), (Lines{"before", "after", "unloaded"}));
    EXPECT_FALSE(plugins().isOn("calltest"));
    EXPECT_EQ(commandIds(), Lines{});
    EXPECT_FALSE(control->getSettings()->getPluginDisabled().empty());
}

TEST_F(PluginLifeTest, aReloadedPluginKeepsItsPlaceInTheContextMenus) {
    for (const std::string name: {"a", "b"}) {
        addPlugin(name, "function initUi() for i = 1, 2 do xoj.commands.add{ id = 'c' .. i, label = '" + name +
                                "' .. i, contextMenu = 'layers', run = print } end end");
    }
    start();
    ContextMenuSection section(control->getCommands(), CommandMenu::LAYERS);
    const xoj::util::GObjectSPtr<GMenu> menu(g_menu_new(), xoj::util::adopt);
    const xoj::util::WidgetSPtr popover(gtk_popover_menu_new_from_model(G_MENU_MODEL(menu.get())), xoj::util::refsink);
    section.insertInto(GTK_POPOVER_MENU(popover.get()), -1);
    const auto labels = [&] {
        Lines result;
        for (const auto& c: xoj::menu::collectMenuCommands(G_MENU_MODEL(menu.get()))) {
            result.push_back(c.label);
        }
        return result;
    };
    EXPECT_EQ(labels(), (Lines{"a1", "a2", "b1", "b2"}));
    plugins().reload("a");
    pump();
    EXPECT_EQ(labels(), (Lines{"a1", "a2", "b1", "b2"}));
}

TEST_F(PluginLifeTest, aPluginReloadsItself) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'again', label = 'Again', run = function()
    xoj.plugin.reload()
    report('after')
end } report('init') end)LUA");
    run("calltest.again");
    run("calltest.again");
    EXPECT_EQ(output(), (Lines{"init", "after", "init", "after", "init"}));
    EXPECT_TRUE(plugins().isOn("calltest"));
}

TEST_F(PluginLifeTest, aReloadFromInitUiDoesNotRepeatForEver) {
    install("function initUi() report('init') xoj.plugin.reload() report('returned') end");
    pump();
    EXPECT_EQ(output(), (Lines{"init", "returned", "init", "returned"}));
}

TEST_F(PluginLifeTest, aPluginWhichSwitchesItselfOffWhileItIsLoaded) {
    install("xoj.plugin.disable() report('loaded')\nfunction initUi() report('init') end");
    pump();
    EXPECT_EQ(output(), (Lines{"loaded", "init"}));
    EXPECT_FALSE(plugins().isOn("calltest"));
    EXPECT_FALSE(plugins().find("calltest")->isStarted());
}

TEST_F(PluginLifeTest, aPluginIsNotClosedWhileItRuns) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'run', label = 'Run', run = function()
    xoj.commands.run('test.switch-off')
    report('still here')
end } end
function onUnload() report('unloaded') end)LUA");
    const Plugin* during = nullptr;
    CommandSpec spec;
    spec.id = "test.switch-off";
    spec.label = "Switch off";
    spec.run = [&]() {
        // As the plugin manager does, from a main loop which runs inside the call
        plugins().setOn("calltest", false);
        pump();
        during = plugins().find("calltest");
        EXPECT_TRUE(during->isStarted());
    };
    auto registration = control->getCommands().add(std::move(spec));
    run("calltest.run");
    EXPECT_EQ(output(), (Lines{"still here", "unloaded"}));
    EXPECT_FALSE(plugins().find("calltest")->isStarted());
}

TEST_F(PluginLifeTest, itsDialogsAreClosedAndTheirAnswersDropped) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'ask', label = 'Ask', run = function()
    app.openDialog('Which?', { [1] = 'This' }, 'answer')
end } end
function answer() report('answered') end)LUA");
    run("calltest.ask");
    ASSERT_EQ(messageDialogs().size(), 1U);
    plugins().setOn("calltest", false);
    pump();
    EXPECT_EQ(messageDialogs().size(), 0U);
    EXPECT_EQ(output(), Lines{});
}

TEST_F(PluginLifeTest, anAnswerMayReloadThePlugin) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'ask', label = 'Ask', run = function()
    app.openDialog('Reload?', { [1] = 'Yes' }, 'answer')
end } report('init') end
function answer() xoj.plugin.reload() report('answered') end)LUA");
    run("calltest.ask");
    ASSERT_EQ(messageDialogs().size(), 1U);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(messageDialogs().front()), "1");
    pump();
    EXPECT_EQ(output(), (Lines{"init", "answered", "init"}));
}

TEST_F(PluginLifeTest, aPluginWhichFailsSaysSoAndLeavesNothing) {
    addPlugin("calltest", "function initUi() end", "", false);
    start();
    rewrite("calltest", "xoj.commands.add{ id = 'half', label = 'Half', run = function() end }\n"
                        "xoj.tools.add{ id = 'half', label = 'Half', press = function() end }\nerror('it broke here')");
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("calltest", true);
    manager.confirmEnable();
    EXPECT_TRUE(manager.isOn("calltest")) << "what the user chose";
    EXPECT_NE(plugins().find("calltest")->getLoadProblem().find("it broke here"), std::string::npos);
    const std::string subtitle = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("calltest")));
    EXPECT_NE(subtitle.find("it broke here"), std::string::npos) << subtitle;
    EXPECT_EQ(commandIds(), Lines{});
    EXPECT_FALSE(control->getToolHandler()->findTool("calltest.half"));
    destroyMessageDialogs();

    rewrite("calltest", "function initUi() report('fine') end");
    plugins().reload("calltest");
    pump();
    EXPECT_EQ(plugins().find("calltest")->getLoadProblem(), "");
    EXPECT_EQ(output(), Lines{"fine"});
}

TEST_F(PluginLifeTest, whatItDidToTheDocumentStays) {
    install(R"LUA(
function initUi() xoj.commands.add{ id = 'draw', label = 'Draw', run = function()
    app.addStrokes{ strokes = { { x = { 10, 100 }, y = { 10, 100 } } }, allowUndoRedoAction = 'grouped' }
end } end)LUA");
    const size_t before = elementCount();
    run("calltest.draw");
    ASSERT_EQ(elementCount(), before + 1);
    plugins().setOn("calltest", false);
    pump();
    EXPECT_EQ(elementCount(), before + 1);
    control->getUndoRedoHandler()->undo();
    pump();
    EXPECT_EQ(elementCount(), before);
    control->getUndoRedoHandler()->redo();
    pump();
    EXPECT_EQ(elementCount(), before + 1);
}

TEST_F(PluginLifeTest, anEraseWhichRunsEndsFirst) {
    install("function initUi() end\nfunction onUnload() report('unloaded') end");
    addStroke(100);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DELETE_STROKE);
    choose(TOOL_ERASER);
    view->onButtonPressEvent(pos(120, 100));
    ASSERT_EQ(elementCount(), 0U);
    plugins().setOn("calltest", false);
    pump();
    // The gesture has its undo step
    EXPECT_TRUE(control->getUndoRedoHandler()->canUndo());
    control->getUndoRedoHandler()->undo();
    pump();
    EXPECT_EQ(elementCount(), 1U);
    view->onButtonReleaseEvent(pos(120, 100));
}

TEST_F(PluginLifeTest, aPluginWithWindowsOfItsOwnNeedsARestart) {
    install("package.loaded.lgi = {}\nfunction initUi() app.registerUi{ menu = 'G', callback = 'x' } end");
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("calltest", false);
    EXPECT_EQ(commandIds(), Lines{});
    EXPECT_TRUE(plugins().isRestartAdvised("calltest"));
    const std::string subtitle = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("calltest")));
    EXPECT_NE(subtitle.find("restart"), std::string::npos) << subtitle;
    manager.setOn("calltest", true);
    EXPECT_EQ(menuLabels(), Lines{"G"});
}

/// 100 times with all a plugin can add, and the manager open. Run with poisoned memory to find what is left behind
TEST_F(PluginLifeTest, oneHundredTimes) {
    install(std::string(EVERYTHING) + R"LUA(
function ask() app.openDialog('?', { 'Ok' }, 'old') end)LUA");
    addPlugin("other", "function initUi() app.registerUi{ menu = 'Other', callback = 'x', toolbarId = 'o' } end");
    const auto ids = commandIds();
    auto manager = PluginManagerDriver(control.get());
    for (int i = 0; i < 100; ++i) {
        manager.setOn("calltest", false);
        EXPECT_FALSE(hasToolItem("Plugin::calltest"));
        manager.setOn("calltest", true);
        plugins().reload("calltest");
        pump();
        plugins().setButtonsHidden("calltest", i % 2);
        pump();
    }
    manager.setOn("calltest", false);
    manager.setOn("calltest", true);
    EXPECT_EQ(commandIds(), ids);
    EXPECT_TRUE(pressKey(GDK_KEY_j));
    EXPECT_EQ(output(), Lines{"old"});
    EXPECT_TRUE(hasToolItem("Plugin::calltest-text"));
}

TEST_F(PluginLifeTest, theIdOfThePluginNamesItsCommands) {
    install("function initUi() xoj.commands.add{ id = 'c', label = 'C', run = function() end } end", "id=my.own-id\n");
    EXPECT_EQ(commandIds(), Lines{"my.own-id.c"});
    EXPECT_TRUE(plugins().find("my.own-id"));
}

TEST_F(PluginLifeTest, aPluginWhoseIdAndFolderNameAreBothTakenIsNotLoaded) {
    addPlugin("aa", "function initUi() app.registerUi{ menu = 'first', callback = 'x' } end", "id=taken\n");
    addPlugin("bb", "function initUi() app.registerUi{ menu = 'second', callback = 'x' } end", "id=zz\n");
    addPlugin("zz", "function initUi() app.registerUi{ menu = 'third', callback = 'x' } end", "id=taken\n");
    start();
    EXPECT_EQ(menuLabels(), (Lines{"first", "second"}));

    // The manager lists it, with the reason
    std::string third;
    for (const std::string& id: plugins().getIds()) {
        if (plugins().find(id)->getName() == "zz") {
            third = id;
        }
    }
    ASSERT_FALSE(third.empty());
    const std::string problem = plugins().find(third)->getLoadProblem();
    EXPECT_NE(problem.find("\"taken\""), std::string::npos) << problem;
    EXPECT_NE(problem.find("\"zz\""), std::string::npos) << problem;
    EXPECT_FALSE(plugins().canBeSwitchedOn(third));
    plugins().setOn(third, false);
    plugins().setOn(third, true);
    pump();
    EXPECT_FALSE(plugins().isOn(third));
    EXPECT_EQ(menuLabels(), (Lines{"first", "second"}));
}

TEST_F(PluginLifeTest, aFolderWithACommaKeepsItsChoice) {
    addPlugin("with,comma", "function initUi() report('comma') end");
    addPlugin("with", "function initUi() report('with') end");
    start();
    plugins().setOn("with,comma", false);
    plugins().setOn("with", false);
    plugins().setOn("with", true);
    pump();
    control->getSettings()->save();
    control->getSettings()->flush();
    const fs::path file = Util::getConfigFile("settings.xml");
    Settings reread(file);
    reread.load();
    std::string enabled = reread.getPluginEnabled();
    std::string disabled = reread.getPluginDisabled();
    // Nothing which the old form would read as another folder
    EXPECT_EQ(enabled, "");
    EXPECT_EQ(disabled, "");

    bool on = true;
    EXPECT_TRUE(reread.getCustomElement("plugins").child("on").getBool("with,comma", on));
    EXPECT_FALSE(on);

    ToolFixture::tearDown();
    start([](Settings& s) {
        s.getCustomElement("plugins").child("on").setBool("with,comma", false);
        s.customSettingsChanged(SettingsGroup::None);
    });
    EXPECT_FALSE(plugins().isOn("with,comma"));
    EXPECT_TRUE(plugins().isOn("with"));
}

TEST_F(PluginLifeTest, aChangeOfAnOlderVersionCounts) {
    addPlugin("calltest", "function initUi() end");
    const std::string path = folderOf("calltest").string();
    // Switched off here, then switched on by a version which only knows the lists
    start([&](Settings& s) {
        s.getCustomElement("plugins").child("on").setBool("calltest", false);
        s.getCustomElement("plugins").setString("enabled", "");
        s.getCustomElement("plugins").setString("disabled", path);
        s.getCustomElement("plugins").setString("buttonsHidden", "");
        s.setPluginDisabled("");
    });
    EXPECT_TRUE(plugins().isOn("calltest"));
}

/// The shipped plugins are beside the first folder of the .ui files: here one of the test
class ShippedPluginTest: public PluginLifeTest {
protected:
    void SetUp() override {
        char* tmp = g_dir_make_tmp("xoj-shipped-XXXXXX", nullptr);
        root = tmp;
        g_free(tmp);
        files.push_back(root);
        fs::create_directories(root / "ui");
        paths.addSearchDirectory(root / "ui");
    }
    fs::path shipped(const std::string& name) {
        const fs::path folder = fs::weakly_canonical(root) / "plugins" / name;
        fs::create_directories(folder);
        std::ofstream(folder / "plugin.ini") << "[default]\nenabled=true\n\n[plugin]\nmainfile=main.lua\n";
        std::ofstream(folder / "main.lua")
                << "function initUi() app.registerUi{ menu = 'shipped', callback = 'x' } end";
        return folder;
    }
    fs::path root;
};

TEST_F(ShippedPluginTest, thePluginOfTheUserWinsOverAShippedOneWithItsId) {
    const fs::path folder = shipped("same");
    addPlugin("same", "function initUi() app.registerUi{ menu = 'of the user', callback = 'x' } end");
    start();
    EXPECT_EQ(menuLabels(), Lines{"of the user"});
    EXPECT_EQ(plugins().getIds(), Lines{"same"});
    plugins().setOn("same", false);
    pump();
    // Older versions run both: neither of them may run there
    const std::string disabled = control->getSettings()->getPluginDisabled();
    EXPECT_NE(disabled.find(folder.string()), std::string::npos) << disabled;
    EXPECT_NE(disabled.find(folderOf("same").string()), std::string::npos) << disabled;
}

TEST_F(ShippedPluginTest, itIsOnIfOneOfTheFoldersWas) {
    const fs::path folder = shipped("same");
    addPlugin("same", "function initUi() app.registerUi{ menu = 'of the user', callback = 'x' } end", "", false);
    start([&](Settings& s) { s.setPluginEnabled(folder.string()); });
    EXPECT_TRUE(plugins().isOn("same"));
    EXPECT_EQ(menuLabels(), Lines{"of the user"});
}

}  // namespace
#endif
