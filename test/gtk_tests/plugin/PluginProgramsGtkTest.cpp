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
#include "gui/dialog/PluginDialogEntry.h"
#include "plugin/Plugin.h"
#include "plugin/PluginController.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"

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
    EXPECT_TRUE(asks("Run other programs:\ntalker\npdftoppm"));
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

TEST_F(PluginProgramsTest, theIconsOfTheQuestionStandBesideTheFirstLine) {
    addUserPlugin("Chat", "", "permissions=processes,files\nprograms=talker, pdftoppm, git");
    start();
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("Chat", true);
    GtkWidget* extra = adw_message_dialog_get_extra_child(question());
    // Where the icon is drawn: its widget is as high as the whole text
    auto middleOfIcon = [](GtkWidget* icon, GtkWidget* row) {
        xoj::util::GObjectSPtr<GdkPaintable> look(gtk_widget_paintable_new(icon), xoj::util::adopt);
        const int w = gtk_widget_get_width(icon), h = gtk_widget_get_height(icon);
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gdk_paintable_snapshot(look.get(), snapshot, w, h);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        EXPECT_TRUE(node);
        if (!node) {
            return -1.F;
        }
        graphene_rect_t area;
        graphene_rect_init(&area, 0, 0, static_cast<float>(w), static_cast<float>(h));
        xoj::util::GObjectSPtr<GdkTexture> texture(
                gsk_renderer_render_texture(gtk_native_get_renderer(gtk_widget_get_native(icon)), node, &area),
                xoj::util::adopt);
        gsk_render_node_unref(node);
        const int tw = gdk_texture_get_width(texture.get()), th = gdk_texture_get_height(texture.get());
        std::vector<guint32> pixels(static_cast<size_t>(tw) * static_cast<size_t>(th));
        gdk_texture_download(texture.get(), reinterpret_cast<guchar*>(pixels.data()), static_cast<gsize>(tw) * 4);
        int top = -1, bottom = -1;
        for (int i = 0; i < tw * th; ++i) {
            if (pixels[static_cast<size_t>(i)] >> 24) {
                top = top < 0 ? i / tw : top;
                bottom = i / tw;
            }
        }
        EXPECT_GE(top, 0) << "nothing is drawn";
        const graphene_point_t inIcon = GRAPHENE_POINT_INIT(
                0, static_cast<float>(top + bottom + 1) / 2 * static_cast<float>(h) / static_cast<float>(th));
        graphene_point_t inRow;
        EXPECT_TRUE(gtk_widget_compute_point(icon, row, &inIcon, &inRow));
        return inRow.y;
    };
    for (const auto& [text, lines]:
         {std::pair{"Read and write your files", 1}, std::pair{"Run other programs:\ntalker\npdftoppm\ngit", 4}}) {
        GtkWidget* label = withText(extra, text);
        ASSERT_TRUE(label) << text;
        GtkWidget* row = gtk_widget_get_ancestor(label, GTK_TYPE_LIST_BOX_ROW);
        ASSERT_TRUE(row);
        GtkWidget* icon = findWidget(row, [](GtkWidget* w) { return GTK_IS_IMAGE(w); });
        ASSERT_TRUE(icon);
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_height(row) > 0; }));
        ASSERT_EQ(pango_layout_get_line_count(gtk_label_get_layout(GTK_LABEL(label))), lines);

        PangoRectangle first;
        pango_layout_index_to_pos(gtk_label_get_layout(GTK_LABEL(label)), 0, &first);
        int x = 0, y = 0;
        gtk_label_get_layout_offsets(GTK_LABEL(label), &x, &y);
        graphene_point_t inRow;
        const graphene_point_t inLabel =
                GRAPHENE_POINT_INIT(0, static_cast<float>(y + PANGO_PIXELS(first.height) / 2.));
        ASSERT_TRUE(gtk_widget_compute_point(label, row, &inLabel, &inRow));
        EXPECT_NEAR(middleOfIcon(icon, row), inRow.y, 2) << text;
        if (lines == 1) {
            EXPECT_NEAR(middleOfIcon(icon, row), gtk_widget_get_height(row) / 2., 2) << "one line looks centered";
        }
    }
    adw_message_dialog_response(question(), "cancel");
    pump();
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
    fs::create_directories(folderOf("Chat") / "relative");
    fs::copy_file(other, folderOf("Chat") / "relative" / "talker");
    g_setenv("PATH", (std::string("relative" G_SEARCHPATH_SEPARATOR_S) + g_getenv("PATH")).c_str(), true);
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
    EXPECT_TRUE(asks("Run other programs:\ntalker\ngit"));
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
    EXPECT_TRUE(asks("Run any program"));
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
    EXPECT_EQ(std::string(adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("Chat"))))
                      .rfind("1 program runs", 0),
              0U)
            << "the closed row says it";
    char* wrong =
            gtk_test_accessible_check_property(GTK_ACCESSIBLE(stop), GTK_ACCESSIBLE_PROPERTY_LABEL, "Stop talker");
    EXPECT_FALSE(wrong) << wrong;
    g_free(wrong);
    GtkWidget* permissions = findWidget(manager.row("Chat"), [](GtkWidget* w) {
        return ADW_IS_ACTION_ROW(w) &&
               g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w)), "Permissions") == 0;
    });
    ASSERT_TRUE(permissions);
    EXPECT_LT(gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(gtk_widget_get_ancestor(stop, ADW_TYPE_ACTION_ROW))),
              gtk_list_box_row_get_index(GTK_LIST_BOX_ROW(permissions)))
            << "what runs is the first of the details";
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
    EXPECT_EQ(gtk_window_get_focus(manager.getWindow()), GTK_WIDGET(manager.stateSwitch("Chat")))
            << "the keyboard goes to the switch of the plugin";
    EXPECT_EQ(std::string(adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("Chat")))).find("runs"),
              std::string::npos);
}

TEST_F(PluginProgramsTest, aPressOnStopSaysAtOnceThatTheProgramIsStopping) {
    addUserPlugin("Chat", "xoj.process.run{ argv = {'talker', 'sleep', '600000'} }\n",
                  "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    ASSERT_TRUE(waitFor([&] { return withText(manager.row("Chat"), "Running: talker") != nullptr; }));
    GtkWidget* stop = findWidget(manager.row("Chat"), [](GtkWidget* w) {
        return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), "Stop") == 0;
    });
    ASSERT_TRUE(stop);
    g_signal_emit_by_name(stop, "clicked");
    EXPECT_TRUE(withText(manager.row("Chat"), "stopping"));
}

TEST_F(PluginProgramsTest, howLongAProgramHasRun) {
    const auto since = [](int seconds) {
        return PluginDialogEntry::describeSince(1, 1 + gint64{seconds} * G_USEC_PER_SEC);
    };
    EXPECT_EQ(since(59), "for less than a minute");
    EXPECT_EQ(since(60), "for 1 minute");
    EXPECT_EQ(since(5 * 60 + 59), "for 5 minutes");
    EXPECT_EQ(since(3600), "for 1 hour");
    EXPECT_EQ(since(2 * 3600), "for 2 hours");
}

TEST_F(PluginProgramsTest, afterAReloadTheRowNamesTheProgramWhichRunsNow) {
    const fs::path bin = Util::getConfigSubfolder("plugins") / "bin";
    fs::create_directories(bin);
    files.push_back(bin);
    fs::copy_file(xoj::test::talkerPath(), bin / "talker-two", fs::copy_options::overwrite_existing);
    g_setenv("PATH", (bin.string() + G_SEARCHPATH_SEPARATOR_S + g_getenv("PATH")).c_str(), true);
    const auto runs = [](const std::string& name) {
        return "xoj.process.run{ argv = {'" + name + "', 'sleep', '600000'} }\n";
    };
    addUserPlugin("Chat", runs("talker"), "permissions=processes,files\nprograms=talker,talker-two");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    ASSERT_TRUE(waitFor([&] { return withText(manager.row("Chat"), "Running: talker") != nullptr; }));

    std::ofstream(folderOf("Chat") / "main.lua") << runs("talker-two");
    plugins().reload("Chat");
    EXPECT_TRUE(waitFor([&] { return withText(manager.row("Chat"), "Running: talker-two") != nullptr; }));
    EXPECT_FALSE(withText(manager.row("Chat"), "Running: talker"));
}

TEST_F(PluginProgramsTest, aNameWhichIsNotUtf8IsShownAsText) {
#ifdef _WIN32
    GTEST_SKIP() << "Windows has no such names";
#endif
    const fs::path bin = Util::getConfigSubfolder("plugins") / "bin";
    fs::create_directories(bin);
    files.push_back(bin);
    fs::copy_file(xoj::test::talkerPath(), bin / "tal\xffker", fs::copy_options::overwrite_existing);
    addUserPlugin("Chat",
                  "xoj.process.run{ argv = {[==[" + bin.string() + "/]==] .. 'tal\\255ker', 'sleep', '600000'} }",
                  "permissions=processes,files");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    const auto running = plugins().find("Chat")->getRunningPrograms();
    ASSERT_EQ(running.size(), 1U);
    EXPECT_TRUE(g_utf8_validate(running.front().name.c_str(), -1, nullptr));
}

TEST_F(PluginProgramsTest, aProgramWhichHasEndedDoesNotRunWhileAJobKeepsItsPluginWaiting) {
    addUserPlugin("Chat",
                  "function work() while true do end end\n"
                  "xoj.process.run{ argv = {'talker', 'sleep', '300'}, onDone = function() report('done') end }\n",
                  "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    switchOn(manager, "Chat");
    auto* plugin = const_cast<Plugin*>(plugins().find("Chat"));
    ASSERT_EQ(plugin->getRunningPrograms().size(), 1U);
    PluginJob job;
    lua_State* L = plugin->getLuaState();
    lua_getglobal(L, "work");
    job.run = std::make_shared<LuaFunction>(*plugin, L);
    job.done = [](xoj::plugin::ScriptJob::End, const std::string&) {};
    ASSERT_TRUE(plugin->startJob(std::move(job)));
    EXPECT_TRUE(waitFor([&] { return plugin->getRunningPrograms().empty(); }, 5));
    EXPECT_TRUE(plugin->hasJob());
    EXPECT_TRUE(output().empty()) << "not told yet";
    plugin->cancelJob();
}

TEST_F(PluginProgramsTest, moreThanTwelveProgramsAreNotAskedAboutAndThePluginDoesNotStart) {
    addUserPlugin("Chat", "report('ran')",
                  "permissions=processes,files\nprograms=p1,p2,p3,p4,p5,p6,p7,p8,p9,p10,p11,p12,p13");
    start();
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("Chat", true);
    pump();
    for (GtkWindow* dialog: messageDialogs()) {  // The error may be shown, not a question
        EXPECT_FALSE(adw_message_dialog_has_response(ADW_MESSAGE_DIALOG(dialog), "enable"));
    }
    EXPECT_TRUE(output().empty()) << "nothing of it ran";
    EXPECT_EQ(plugins().getPermissionProblem("Chat"), "") << "it does not wait for an answer";
    const std::string subtitle = adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(manager.row("Chat")));
    EXPECT_NE(subtitle.find("more than 12 programs"), std::string::npos) << subtitle;

    // Nothing was kept as allowed: with fewer names the user is asked
    writeIni("Chat", "permissions=processes,files\nprograms=p1", false);
    plugins().reload("Chat");
    pump();
    EXPECT_FALSE(plugins().isOn("Chat"));
    EXPECT_TRUE(output().empty());
}

TEST_F(PluginProgramsTest, inASmallWindowTheNamesScrollAndTheWarningAndTheButtonsStayInSight) {
    std::string programs;
    for (char c = 'a'; c < 'a' + 12; ++c) {
        programs += (programs.empty() ? "" : ",") + std::string(64, c);
    }
    addUserPlugin("Chat", "", "permissions=processes,files,edit\nprograms=" + programs);
    start();
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("Chat", true);
    GtkWidget* dialog = GTK_WIDGET(question());
    ASSERT_TRUE(dialog);
    int minimum = 0;
    gtk_widget_measure(dialog, GTK_ORIENTATION_VERTICAL, 360, &minimum, nullptr, nullptr, nullptr);
    EXPECT_LE(minimum, 400);
    runMainLoop(500);
    GtkWidget* list = findWidget(dialog, [](GtkWidget* w) { return GTK_IS_LIST_BOX(w); });
    ASSERT_TRUE(list);
    GtkWidget* scroller = gtk_widget_get_ancestor(list, GTK_TYPE_SCROLLED_WINDOW);
    ASSERT_TRUE(scroller);
    EXPECT_LE(gtk_widget_get_height(scroller), 250) << "the list has a height at which it scrolls";
    // The display of the test decides the size of a window by itself: it is laid out here as a window of this size
    const GtkAllocation small{0, 0, 360, 400};
    gtk_widget_size_allocate(dialog, &small, -1);

    const auto inSight = [&](GtkWidget* w, const char* what) {
        ASSERT_TRUE(w) << what;
        graphene_rect_t at{};
        ASSERT_TRUE(gtk_widget_compute_bounds(w, dialog, &at)) << what;
        EXPECT_GE(at.origin.y, 0) << what;
        EXPECT_LE(at.origin.y + at.size.height, 400) << what;
        // Nothing around it has to be scrolled to see it
        for (GtkWidget* outer = gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW); outer;
             outer = gtk_widget_get_ancestor(gtk_widget_get_parent(outer), GTK_TYPE_SCROLLED_WINDOW)) {
            GtkAdjustment* v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(outer));
            EXPECT_LE(gtk_adjustment_get_upper(v), gtk_adjustment_get_page_size(v) + 0.5) << what;
        }
    };
    inSight(findWidget(dialog,
                       [](GtkWidget* w) {
                           return GTK_IS_LABEL(w) && std::string(gtk_label_get_text(GTK_LABEL(w))) ==
                                                             "A program can do everything you can do.";
                       }),
            "the warning");
    for (const char* label: {"Cancel", "Switch on"}) {
        inSight(findWidget(dialog,
                           [&](GtkWidget* w) {
                               return GTK_IS_BUTTON(w) && g_strcmp0(gtk_button_get_label(GTK_BUTTON(w)), label) == 0;
                           }),
                label);
    }
    EXPECT_GE(gtk_widget_get_height(scroller), 50) << "names are seen";
    GtkAdjustment* v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
    EXPECT_GT(gtk_adjustment_get_upper(v), gtk_adjustment_get_page_size(v)) << "the names scroll";
}

TEST_F(PluginProgramsTest, aListWhichChangedWhileTheQuestionWasOpenIsNotWhatWasAllowed) {
    addUserPlugin("Chat", "report('ran')", "permissions=processes,files\nprograms=talker");
    start();
    auto manager = PluginManagerDriver(control.get());
    manager.setOn("Chat", true);
    ASSERT_TRUE(question());
    writeIni("Chat", "permissions=processes,files\nprograms=talker,git", false);
    adw_message_dialog_response(question(), "enable");
    pump();
    EXPECT_TRUE(output().empty());
    EXPECT_FALSE(plugins().isOn("Chat"));
}

TEST_F(PluginProgramsTest, theNamesOfAPluginWhichAnOlderVersionHadOnAreKept) {
    addUserPlugin("Old", "report('ran')", "permissions=processes,files\nprograms=talker");
    start([&](Settings& settings) { settings.setPluginEnabled(folderOf("Old").string()); });
    ASSERT_EQ(output(), Lines{"ran"});
    writeIni("Old", "permissions=processes,files\nprograms=talker,git", false);
    plugins().reload("Old");
    pump();
    EXPECT_FALSE(plugins().isOn("Old"));
    EXPECT_EQ(output(), Lines{"ran"});
}

}  // namespace

#endif
