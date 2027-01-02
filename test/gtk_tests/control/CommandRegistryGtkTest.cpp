/*
 * Xournal++
 *
 * The registry of the commands which are added while the program runs, in the window of the application
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "control/RecentManager.h"
#include "control/commands/CommandRegistry.h"
#include "gui/CommandPalette.h"
#include "gui/ShortcutSheet.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/menus/MenuIndex.h"
#include "gui/menus/SharedKeys.h"

using xoj::util::Registration;

namespace {

CommandSpec makeSpec(const std::string& id, std::function<void()> run = [] {}) {
    CommandSpec spec;
    spec.id = id;
    spec.group = {"/plugins/sample", "sample"};
    spec.label = "Label of " + id;
    spec.run = std::move(run);
    return spec;
}

KeyEvent key(guint keyval) {
    KeyEvent event{};
    event.keyval = keyval;
    event.state = GdkModifierType(0);
    return event;
}

class CommandRegistryTest: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override { ToolFixture::setUp(); }
    void TearDown() override {
        registrations.clear();
        ToolFixture::tearDown();
    }

    CommandRegistry& commands() const { return control->getCommands(); }

    void add(CommandSpec spec) {
        auto registration = commands().add(std::move(spec));
        ASSERT_TRUE(registration);
        registrations.push_back(std::move(*registration));
    }

    std::vector<xoj::menu::MenuCommand> menuEntries(const std::string& label) const {
        auto all = xoj::menu::collectMenuCommands(window->getMenuModel());
        std::erase_if(all, [&](const auto& c) { return c.label != label; });
        return all;
    }

    GtkWidget* findButton(const std::string& action) const {
        for (GtkWidget* w = gtk_widget_get_first_child(window->get("tbTop1")); w; w = gtk_widget_get_next_sibling(w)) {
            const char* name = GTK_IS_ACTIONABLE(w) ? gtk_actionable_get_action_name(GTK_ACTIONABLE(w)) : nullptr;
            if (name && action == name) {
                return w;
            }
        }
        return nullptr;
    }

    /// Without the recent files: the list of the system changes at any time, e.g. for a document of an earlier test
    size_t menuSizeWithoutRecentFiles() const {
        auto all = xoj::menu::collectMenuCommands(window->getMenuModel());
        std::erase_if(all, [](const auto& c) {
            return c.action == "win.open-file-at" || c.action == "win.remove-file-at" ||
                   c.action == "win.clear-recent-files" || c.action == "always-disabled-action";
        });
        return all.size();
    }

    std::vector<Registration> registrations;
};

TEST_F(CommandRegistryTest, anIdIsTakenOnceAndIsFreeAfterTheRemoval) {
    EXPECT_FALSE(commands().add(makeSpec("")));
    auto first = commands().add(makeSpec("a.b"));
    ASSERT_TRUE(first);
    EXPECT_FALSE(commands().add(makeSpec("a.b")));
    first.reset();
    EXPECT_EQ(commands().find("a.b"), nullptr);
    EXPECT_TRUE(commands().add(makeSpec("a.b")));
}

TEST_F(CommandRegistryTest, aWindowWhichIsGoneWithoutBeingDetachedIsForgotten) {
    CommandRegistry registry([] {});
    auto* gone = GTK_APPLICATION_WINDOW(gtk_application_window_new(app));
    registry.attachWindow(gone);
    gtk_window_destroy(GTK_WINDOW(gone));
    pump();
    auto registration = registry.add(makeSpec("a.late"));
    EXPECT_TRUE(registration);
    pump();
}

/// Ids which differ only in characters which an action cannot have in its name
TEST_F(CommandRegistryTest, everyCommandHasAnActionOfItsOwn) {
    std::vector<std::string> ran;
    for (const std::string id: {"my plugin.x", "my_plugin.x", "my-plugin.x", "\u00fc.x"}) {
        add(makeSpec(id, [&ran, id] { ran.push_back(id); }));
        EXPECT_TRUE(g_action_name_is_valid(commands().find(id)->action.c_str() + 4)) << commands().find(id)->action;
        EXPECT_TRUE(commands().run(id));
    }
    EXPECT_EQ(ran, (std::vector<std::string>{"my plugin.x", "my_plugin.x", "my-plugin.x", "\u00fc.x"}));
}

TEST_F(CommandRegistryTest, aSwitchFlipsBeforeItRuns) {
    std::vector<bool> states;
    auto spec = makeSpec("s.on", [&] { states.push_back(*commands().find("s.on")->spec.checked); });
    spec.checked = false;
    add(std::move(spec));
    EXPECT_TRUE(commands().run("s.on"));
    EXPECT_TRUE(commands().run("s.on"));
    EXPECT_EQ(states, (std::vector<bool>{true, false}));

    const auto entries = menuEntries("Label of s.on");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_FALSE(xoj::menu::isCommandChecked(GTK_WINDOW(window->getWindow()), entries[0]));
    commands().setChecked("s.on", true);
    EXPECT_TRUE(xoj::menu::isCommandChecked(GTK_WINDOW(window->getWindow()), entries[0]));
    EXPECT_EQ(states.size(), 2u) << "setting the state does not run it";
}

TEST_F(CommandRegistryTest, aDisabledCommandDoesNotRunButKeepsItsKey) {
    int ran = 0;
    auto spec = makeSpec("d.x", [&] { ++ran; });
    spec.canvasKey = "j";
    spec.enabled = false;
    add(std::move(spec));
    EXPECT_FALSE(commands().run("d.x"));
    EXPECT_TRUE(commands().handleKey(key(GDK_KEY_j)));
    EXPECT_FALSE(commands().handleKey(key(GDK_KEY_k)));
    EXPECT_EQ(ran, 0);

    // A job which ends does not make it available
    control->block("job");
    control->unblock("job");
    EXPECT_FALSE(commands().run("d.x"));
    commands().setEnabled("d.x", true);
    EXPECT_TRUE(commands().run("d.x"));
    control->block("job");
    EXPECT_FALSE(commands().run("d.x"));
    control->unblock("job");
    EXPECT_TRUE(commands().handleKey(key(GDK_KEY_j)));
    EXPECT_EQ(ran, 2);
}

/// As a plugin which exports: its commands wait, and nobody else's
TEST_F(CommandRegistryTest, theCommandsOfOneGroupCanBeBlocked) {
    int ran = 0;
    const auto of = [&](const char* group, const char* id) {
        auto spec = makeSpec(id, [&] { ++ran; });
        spec.group = {group, group};
        return spec;
    };
    add(of("one", "one.a"));
    add(of("two", "two.a"));
    commands().setGroupBlocked("one", true);
    EXPECT_FALSE(commands().run("one.a"));
    EXPECT_TRUE(commands().run("two.a"));
    add(of("one", "one.late"));
    EXPECT_FALSE(commands().run("one.late")) << "added meanwhile";
    control->block("job");
    control->unblock("job");
    EXPECT_FALSE(commands().run("one.a")) << "a job which ends does not end this";
    commands().setEnabled("one.a", false);
    commands().setGroupBlocked("one", false);
    EXPECT_FALSE(commands().run("one.a")) << "disabled meanwhile";
    EXPECT_TRUE(commands().run("one.late"));
    EXPECT_EQ(ran, 2);
}

TEST_F(CommandRegistryTest, builtInActionsRunByTheirNames) {
    const double before = control->getZoomControl()->getZoom();
    EXPECT_TRUE(commands().run("zoom-in"));
    pump();
    EXPECT_GT(control->getZoomControl()->getZoom(), before);
    EXPECT_FALSE(commands().run("select-tool")) << "it needs to know which tool";
    EXPECT_FALSE(commands().run("undo")) << "there is nothing to undo";
    EXPECT_FALSE(commands().run("no-such-action"));
}

TEST_F(CommandRegistryTest, aCommandCanRemoveItselfAndOthersWhileItRuns) {
    std::vector<std::string> ran;
    auto registerKey = [&](const std::string& id, std::function<void()> run) {
        auto spec = makeSpec(id, std::move(run));
        spec.canvasKey = "j";
        spec.toolbarName = "Plugin::" + id;
        add(std::move(spec));
    };
    registerKey("r.a", [&, marker = std::string(100, 'x')] {
        registrations.clear();
        ran.push_back(marker);  // The function is there until it has returned
    });
    registerKey("r.b", [&] { ran.push_back("b"); });
    pump();
    EXPECT_TRUE(commands().handleKey(key(GDK_KEY_j)));
    EXPECT_EQ(ran, std::vector<std::string>{std::string(100, 'x')});
    EXPECT_TRUE(commands().getCommands().empty());
    EXPECT_FALSE(commands().handleKey(key(GDK_KEY_j)));
    pump();
}

TEST_F(CommandRegistryTest, theNewLabelIsShownEverywhere) {
    auto spec = makeSpec("l.x");
    spec.toolbarName = "Plugin::l.x";
    spec.menuPath = "Deep";
    add(std::move(spec));
    add(makeSpec("l.y"));
    pump();
    GtkWidget* button = findButton(commands().find("l.x")->action);
    ASSERT_TRUE(button);
    commands().setLabel("l.x", "Another");
    EXPECT_EQ(menuEntries("Label of l.x").size(), 0u);
    ASSERT_EQ(menuEntries("Another").size(), 1u);
    EXPECT_EQ(menuEntries("Label of l.y").size(), 1u);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(button), "Another");
}

TEST_F(CommandRegistryTest, theSheetAndThePaletteKnowTheKeysOfTheCanvas) {
    auto spec = makeSpec("k.x");
    spec.canvasKey = "<Shift>j";
    add(std::move(spec));
    const auto entries = menuEntries("Label of k.x");
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].canvasKey, "<Shift>j");
    size_t rows = 0;
    for (const auto& group: collectShortcutGroups(app, window->getMenuModel())) {
        for (const auto& row: group.rows) {
            if (row.description.find("Label of k.x") != std::string::npos) {
                ++rows;
                EXPECT_EQ(row.keys, (std::vector<std::string>{"Shift", "J"}));
            }
        }
    }
    EXPECT_EQ(rows, 1u);
}

TEST_F(CommandRegistryTest, sharedKeysAreDescribed) {
    auto one = makeSpec("one");
    one.accelerator = "<Control><Shift>F9";
    one.canvasKey = "p";  // the pen
    add(std::move(one));
    auto two = makeSpec("two");
    two.group = {"/plugins/other", "other"};
    two.accelerator = "<Shift><Control>F9";
    two.canvasKey = "j";
    add(std::move(two));
    auto three = makeSpec("three");
    three.accelerator = "<Control>z";
    three.canvasKey = "j";
    add(std::move(three));
    auto alone = makeSpec("alone");
    alone.accelerator = "<Control><Shift>F8";
    add(std::move(alone));

    using Lines = std::vector<std::string>;
    EXPECT_EQ(xoj::menu::describeSharedKeys(commands(), "/plugins/sample", app, window->getMenuModel()),
              (Lines{"Ctrl+Shift+F9 is the key of \"Label of one\" and of: Label of two",
                     "P is the key of \"Label of one\" and of: Pen (leaves shapes)",
                     "Ctrl+Z is the key of \"Label of three\" and of: Undo",
                     "J is the key of \"Label of three\" and of: Label of two"}));
    EXPECT_EQ(xoj::menu::describeSharedKeys(commands(), "/plugins/other", app, window->getMenuModel()),
              (Lines{"Ctrl+Shift+F9 is the key of \"Label of two\" and of: Label of one",
                     "J is the key of \"Label of two\" and of: Label of three"}));
    EXPECT_TRUE(xoj::menu::describeSharedKeys(commands(), "/plugins/third", app, window->getMenuModel()).empty());
}

/// To be run with poisoned memory too
TEST_F(CommandRegistryTest, commandsComeAndGoWhileMenuPaletteAndToolbarAreShown) {
    GtkWindow* win = GTK_WINDOW(window->getWindow());
    auto model = [this] { return window->getMenuModel(); };
    CommandPalette palette(win, window->get("popoverAnchor"), model, [] {});
    ShortcutSheet sheet(win, window->get("popoverAnchor"), model, [] {});
    const size_t menuSize = menuSizeWithoutRecentFiles();
    const fs::path recentFile = fs::temp_directory_path() / "comes-while-the-menu-is-shown.xopp";
    int ran = 0;
    for (int i = 0; i < 100; ++i) {
        if (i == 5) {
            RecentManager::addRecentFileFilename(recentFile);
        }
        auto spec = makeSpec("come.and.go", [&] { ++ran; });
        spec.menuPath = "Some/Where";
        spec.toolbarName = "Plugin::come.and.go";
        spec.accelerator = "<Control><Shift>F9";
        spec.canvasKey = "j";
        spec.checked = i % 2 == 0;
        auto registration = commands().add(std::move(spec));
        ASSERT_TRUE(registration);
        const std::string action = commands().find("come.and.go")->action;
        if (i % 10 == 0) {
            i % 20 == 0 ? palette.open() : sheet.open();
        }
        if (i % 3 != 0) {  // sometimes it goes before the toolbar was built with it
            pump();
            GtkWidget* button = findButton(action);
            ASSERT_TRUE(button);
            g_signal_emit_by_name(button, "clicked");
        } else {
            commands().run("come.and.go");
        }
        ASSERT_EQ(ran, i + 1);
        ASSERT_EQ(menuEntries("Label of come.and.go").size(), 1u);

        registration.reset();
        if (i % 7 != 0) {
            pump();
            ASSERT_EQ(findButton(action), nullptr);
        }
        ASSERT_EQ(menuSizeWithoutRecentFiles(), menuSize);
        ASSERT_FALSE(g_action_map_lookup_action(G_ACTION_MAP(win), action.c_str() + 4));
        ASSERT_FALSE(commands().handleKey(key(GDK_KEY_j)));
        char** left = gtk_application_get_actions_for_accel(app, "<Control><Shift>F9");
        ASSERT_EQ(g_strv_length(left), 0u);
        g_strfreev(left);
    }
    RecentManager::removeRecentFileFilename(recentFile);
    pump();
}

/// The owner of a registration may be destroyed after the window and the registry
TEST(CommandRegistryLifetimeTest, aRegistrationMayOutliveTheRegistry) {
    auto registry = std::make_unique<CommandRegistry>([] {});
    auto registration = registry->add(makeSpec("late"));
    ASSERT_TRUE(registration);
    registry.reset();
    registration.reset();
}

}  // namespace
