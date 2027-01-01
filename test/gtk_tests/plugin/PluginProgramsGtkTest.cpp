/*
 * Xournal++
 *
 * programs= of plugin.ini: the question names the programs, nothing runs without the answer, an update which names
 * another one is asked about, and the plugin manager shows what runs and stops it
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "util/PathUtil.h"

#include "InstalledPluginFixture.h"
#include "PluginManagerDriver.h"
#include "Talker.h"
#include "WaitFor.h"

#ifdef ENABLE_PLUGINS

namespace {

using xoj::test::isAlive;
using xoj::test::readPid;
using xoj::test::runMainLoop;
using xoj::test::talkerInLua;
using xoj::test::waitFor;

/// The first label with this text
GtkWidget* withText(GtkWidget* root, const std::string& text) {
    return findWidget(root, [&](GtkWidget* w) { return GTK_IS_LABEL(w) && gtk_label_get_text(GTK_LABEL(w)) == text; });
}

class PluginProgramsTest: public InstalledPluginTest {
protected:
    void SetUp() override {
        before = g_getenv("PATH");
        g_setenv("PATH",
                 (fs::path(xoj::test::talkerPath()).parent_path().string() + G_SEARCHPATH_SEPARATOR_S + before).c_str(),
                 true);
    }
    void TearDown() override {
        destroyMessageDialogs();
        InstalledPluginTest::TearDown();
        g_setenv("PATH", before.c_str(), true);
    }

    PluginController& plugins() const { return *control->getPluginController(); }
    fs::path folderOf(const std::string& name) const { return Util::getConfigSubfolder("plugins") / name; }

    void writeIni(const std::string& name, const std::string& lines, bool defaultEnabled) {
        std::ofstream(folderOf(name) / "plugin.ini")
                << "[default]\nenabled=" << (defaultEnabled ? "true" : "false") << "\n\n[plugin]\nmainfile=main.lua\n"
                << lines << "\n";
    }
    /// A plugin which the user has not switched on yet
    void addUserPlugin(const std::string& name, const std::string& script, const std::string& lines) {
        addPlugin(name, script, lines + "\n", false);
    }
    void switchOn(PluginManagerDriver& manager, const std::string& name) {
        manager.setOn(name, true);
        manager.confirmEnable();
        pump();
    }
    AdwMessageDialog* question() const {
        const auto dialogs = messageDialogs();
        EXPECT_EQ(dialogs.size(), 1U);
        return dialogs.empty() ? nullptr : ADW_MESSAGE_DIALOG(dialogs.front());
    }
    bool asks(const std::string& line) const {
        AdwMessageDialog* dialog = question();
        return dialog && withText(adw_message_dialog_get_extra_child(dialog), line);
    }
    /// What xoj.process.run of the plugin says
    static std::string tryToRun(const std::string& argv) {
        return "local ok, e = pcall(xoj.process.run, { argv = " + argv +
               " })\nreport(ok and 'started' or (tostring(e):gsub('^.-:%d+: ', '')))\n";
    }

    std::string before;
};

TEST_F(PluginProgramsTest, theQuestionNamesTheProgramsAndNothingRunsBeforeTheAnswer) {
    addUserPlugin("Chat", "report('ran')\n" + tryToRun("{'talker'}"),
                  "permissions=processes,files\nprograms=talker, pdftoppm");
    start();
    auto manager = PluginManagerDriver(control.get());

    manager.setOn("Chat", true);
    EXPECT_TRUE(asks("Run other programs: talker, pdftoppm"));
    EXPECT_TRUE(asks("A program can do everything you can do."));
    EXPECT_TRUE(output().empty());
    adw_message_dialog_response(question(), "cancel");
    pump();
    EXPECT_FALSE(plugins().isOn("Chat"));
    EXPECT_FALSE(plugins().find("Chat")->isStarted());
    EXPECT_TRUE(output().empty()) << "nothing of the plugin ran";

    switchOn(manager, "Chat");
    EXPECT_EQ(output(), (Lines{"ran", "started"}));
}

TEST_F(PluginProgramsTest, onlyTheNamedProgramsAndNoOtherWayToStartOne) {
    addUserPlugin("Chat",
                  "report(os.execute == nil) report(io.popen == nil)\n" + tryToRun("{'git'}") +
                          tryToRun("{'/bin/sh'}") + tryToRun("{'./talker'}") +
                          "local ok, e = pcall(xoj.process.run, { argv = {'talker'}, env = { PATH = '/x' } })\n"
                          "report(not ok and tostring(e):find('env.PATH', 1, true) ~= nil)\n",
                  "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    const Lines out = output();
    ASSERT_EQ(out.size(), 6U);
    EXPECT_EQ(out[0], "true");
    EXPECT_EQ(out[1], "true");
    for (int i = 2; i < 5; ++i) {
        EXPECT_NE(out[i].find("it is not listed under programs= in plugin.ini"), std::string::npos) << out[i];
    }
    EXPECT_EQ(out[5], "true");
}

TEST_F(PluginProgramsTest, theNameIsLookedForInThePathOfTheApplicationNotInTheFolderOfThePlugin) {
    addUserPlugin("Chat",
                  "xoj.process.run{ argv = {'talker', 'print', 'the real one'},\n"
                  "  onDone = function(r) report(r.stdout) end }\n",
                  "permissions=processes,files\nprograms=talker");
    // One of the same name in the folder of the plugin, which is the working folder
    const fs::path other = folderOf("Chat") / "talker";
    std::ofstream(other) << "#!/bin/sh\necho the one of the plugin\n";
    fs::permissions(other, fs::perms::owner_all);
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    ASSERT_TRUE(waitFor([&] { return !output().empty(); }, 10));
    EXPECT_EQ(output(), Lines{"the real one"});
}

TEST_F(PluginProgramsTest, anUpdateWithAnotherProgramIsAskedAboutAndOneWithFewerIsNot) {
    addUserPlugin("Chat", "report('ran')", "permissions=processes,files\nprograms=talker,git");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    ASSERT_EQ(output().size(), 1U);

    writeIni("Chat", "permissions=processes,files\nprograms=talker", false);
    plugins().reload("Chat");
    pump();
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("Chat"));
    EXPECT_EQ(output().size(), 2U);

    // Also one which was named before it was left out
    writeIni("Chat", "permissions=processes,files\nprograms=talker,git", false);
    plugins().reload("Chat");
    pump();
    EXPECT_FALSE(plugins().isOn("Chat"));
    EXPECT_EQ(output().size(), 2U) << "nothing of it ran";
    EXPECT_NE(plugins().getPermissionProblem("Chat").find("Programs: git"), std::string::npos)
            << plugins().getPermissionProblem("Chat");
    manager.setOn("Chat", true);
    EXPECT_TRUE(asks("Run other programs: talker, git"));
}

TEST_F(PluginProgramsTest, takingTheLineAwayIsAskedAbout) {
    addUserPlugin("Chat", "report('ran')", "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    writeIni("Chat", "permissions=processes,files", false);
    plugins().reload("Chat");
    pump();
    EXPECT_FALSE(plugins().isOn("Chat"));
    EXPECT_EQ(output().size(), 1U);
}

TEST_F(PluginProgramsTest, aPluginWhichWasAllowedBeforeGoesOnWithoutAQuestion) {
    addUserPlugin("Old", "report(os.execute ~= nil)\n" + tryToRun("{'talker'}"), "permissions=processes,files");
    start();
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("Old", true);
    EXPECT_TRUE(asks("Run other programs"));
    adw_message_dialog_response(question(), "enable");
    pump();
    EXPECT_EQ(output(), (Lines{"true", "started"}));

    // It names its programs now: less than before
    writeIni("Old", "permissions=processes,files\nprograms=talker", false);
    plugins().reload("Old");
    pump();
    EXPECT_TRUE(messageDialogs().empty());
    EXPECT_TRUE(plugins().isOn("Old"));
    EXPECT_EQ(output(), (Lines{"true", "started", "false", "started"}));
}

TEST_F(PluginProgramsTest, theManagerShowsWhatRunsAndStopEndsItAndWhatItStarted) {
    addUserPlugin("Chat",
                  "xoj.process.run{ argv = {'talker', 'pid', 'own', 'spawn', 'child', '60000', 'print', 'secret',\n"
                  "  'wait'}, onDone = function(r) report('done ' .. tostring(r.stopped)) end }\n",
                  "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    ASSERT_TRUE(waitFor([&] { return readPid(folderOf("Chat") / "child") > 0; }, 10));
    const long own = readPid(folderOf("Chat") / "own");
    const long child = readPid(folderOf("Chat") / "child");
    adw_expander_row_set_expanded(ADW_EXPANDER_ROW(manager.row("Chat")), true);
    ASSERT_TRUE(waitFor([&] { return withText(manager.row("Chat"), "Running: talker") != nullptr; }));
    EXPECT_TRUE(withText(manager.row("Chat"), "for less than a minute"));
    EXPECT_FALSE(findWidget(manager.row("Chat"), [](GtkWidget* w) {
        return GTK_IS_LABEL(w) && std::string(gtk_label_get_text(GTK_LABEL(w))).find("secret") != std::string::npos;
    })) << "no arguments";

    GtkWidget* stop = findWidget(manager.row("Chat"), [](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), "Stop") == 0;
    });
    ASSERT_TRUE(stop);
    // The details are still opening: a button which is not on the screen takes no press
    ASSERT_TRUE(waitFor([&] { return gtk_widget_get_mapped(stop); }));
    EXPECT_TRUE(gtk_widget_grab_focus(stop)) << "the keyboard reaches it";
    gtk_widget_activate(stop);  // As Enter does
    EXPECT_TRUE(waitFor([&] {
        const auto running = plugins().find("Chat")->getRunningPrograms();
        return running.empty() || running.front().stopping;
    })) << "the button did nothing";
    ASSERT_TRUE(waitFor([&] { return !isAlive(own) && !isAlive(child); }, 10));
    ASSERT_TRUE(waitFor([&] { return !output().empty(); }, 10));
    EXPECT_EQ(output(), Lines{"done true"});
    ASSERT_TRUE(waitFor([&] { return !withText(manager.row("Chat"), "Running: talker"); }, 5));
    GtkWidget* focus = gtk_window_get_focus(manager.getWindow());
    EXPECT_TRUE(focus && gtk_widget_is_ancestor(focus, manager.row("Chat"))) << "the keyboard stays at the plugin";
}

}  // namespace

#endif
