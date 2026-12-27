#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/ShortcutSheet.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/BareKeyShortcuts.h"
#include "gui/menus/MenuIndex.h"
#include "gui/menus/menubar/Menubar.h"
#include "gui/widgets/XournalWidget.h"

// The key registry against the real main window: its actions and its menu model.
class KeyRegistryGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.KeyRegistryGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        control->getToolController().selectTool(TOOL_PEN);
        window->show(nullptr);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    void TearDown() override {
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        while (g_main_context_iteration(nullptr, false)) {}
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(KeyRegistryGtkTest, everyBareKeyActionExistsOnTheWindow) {
    auto* actions = G_ACTION_MAP(window->getWindow());
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        SCOPED_TRACE(b.keyLabel);
        const std::string action = b.action;
        ASSERT_EQ(action.rfind("win.", 0), 0u) << action;
        EXPECT_NE(g_action_map_lookup_action(actions, action.c_str() + 4), nullptr) << action;
    }
}

TEST_F(KeyRegistryGtkTest, everyToolKeySelectsThePaletteCommandsTool) {
    auto* canvas = window->getXournal()->getWidget();
    ASSERT_TRUE(gtk_widget_grab_focus(canvas));
    int checked = 0;
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        if (std::string(b.action) != "win.select-tool") {
            continue;
        }
        SCOPED_TRACE(b.keyLabel);
        control->getToolController().selectTool(TOOL_PEN == b.target ? TOOL_ERASER : TOOL_PEN);
        const std::string label = b.keyLabel;
        const bool shifted = label.starts_with("Shift+");
        ASSERT_EQ(label.size(), shifted ? 7u : 1u);
        const guint keyval = static_cast<guint>(std::tolower(label.back()));
        EXPECT_TRUE(xoj::keys::handleBareKey(control.get(), keyval, shifted ? GDK_SHIFT_MASK : GdkModifierType(0)));
        EXPECT_EQ(static_cast<gint64>(control->getToolHandler()->getToolType()), b.target);
        ++checked;
    }
    EXPECT_GE(checked, 9);
}

TEST_F(KeyRegistryGtkTest, theMenuCommandsOfTheBareKeysGetTheirHint) {
    const auto commands = xoj::menu::collectMenuCommands(window->getMenubar()->getModel());
    ASSERT_FALSE(commands.empty());
    std::set<std::string> hinted;
    for (const auto& cmd: commands) {
        if (auto key = xoj::keys::bareKeyFor(cmd.action, cmd.target.get())) {
            hinted.insert(*key);
        }
    }
    // The tools the toolbar and the Tools menu also offer, the drawing shapes and the shortcut sheet.
    for (const char* key: {"V", "G", "P", "H", "E", "I", "M", "Shift+I", "R", "O", "A", "?"}) {
        EXPECT_TRUE(hinted.contains(key)) << key;
    }
}

TEST_F(KeyRegistryGtkTest, sheetListsEachBareKeyOnceAndNoCommandTwice) {
    const auto groups = collectShortcutGroups(app, window->getMenubar()->getModel());
    std::multiset<std::string> descriptions;
    std::multiset<std::vector<std::string>> capRows;
    for (const auto& g: groups) {
        for (const auto& row: g.rows) {
            EXPECT_FALSE(row.keys.empty()) << row.description;
            descriptions.insert(row.description);
            capRows.insert(row.keys);
        }
    }
    for (const auto& b: xoj::keys::bareKeyBindings()) {
        EXPECT_EQ(capRows.count(xoj::keys::keyCaps(b.keyLabel)), 1u) << b.keyLabel;
    }
    // The window accelerators come from the registry, not a second time from the Help menu.
    EXPECT_LE(descriptions.count("Command palette"), 1u);
    EXPECT_LE(descriptions.count("Keyboard shortcuts"), 1u);
    EXPECT_EQ(descriptions.count("Close popover, finish editing, clear selection, else default tool"), 1u);
}

TEST_F(KeyRegistryGtkTest, iIsTextAndShiftIIsImage) {
    ASSERT_TRUE(gtk_widget_grab_focus(window->getXournal()->getWidget()));
    auto* tools = control->getToolHandler();
    EXPECT_TRUE(xoj::keys::handleBareKey(control.get(), GDK_KEY_i, GdkModifierType(0)));
    EXPECT_EQ(tools->getToolType(), TOOL_TEXT);
    EXPECT_TRUE(xoj::keys::handleBareKey(control.get(), GDK_KEY_I, GDK_SHIFT_MASK));
    EXPECT_EQ(tools->getToolType(), TOOL_IMAGE);
    EXPECT_TRUE(xoj::keys::handleBareKey(control.get(), GDK_KEY_t, GdkModifierType(0)));
    EXPECT_EQ(tools->getToolType(), TOOL_TEXT);
    // Shift+J needs Shift: plain J does nothing.
    EXPECT_FALSE(xoj::keys::handleBareKey(control.get(), GDK_KEY_j, GdkModifierType(0)));
    EXPECT_TRUE(xoj::keys::handleBareKey(control.get(), GDK_KEY_J, GDK_SHIFT_MASK));
}

TEST_F(KeyRegistryGtkTest, defaultToolOfAFreshConfigurationIsSmartSelect) {
    EXPECT_EQ(control->getSettings()->getButtonConfig(BUTTON_DEFAULT)->getAction(), TOOL_SMART_SELECT);
    control->getToolController().selectTool(TOOL_ERASER);
    control->getToolController().selectDefaultTool();
    EXPECT_EQ(control->getToolHandler()->getToolType(), TOOL_SMART_SELECT);
}

// Menu XML and ActionProperties register on the same application: GTK runs the first enabled action of a key, so a
// second binding would act whenever the first action is disabled.
TEST_F(KeyRegistryGtkTest, noAcceleratorIsBoundToTwoActions) {
    gchar** actions = gtk_application_list_action_descriptions(app);
    std::set<std::string> doubles;
    size_t checked = 0;
    for (gchar** action = actions; *action; ++action) {
        gchar** accels = gtk_application_get_accels_for_action(app, *action);
        for (gchar** accel = accels; *accel; ++accel) {
            gchar** bound = gtk_application_get_actions_for_accel(app, *accel);
            std::string names;
            for (gchar** name = bound; *name; ++name) {
                names += std::string(" ") + *name;
            }
            if (g_strv_length(bound) > 1) {
                doubles.insert(std::string(*accel) + ":" + names);
            }
            ++checked;
            g_strfreev(bound);
        }
        g_strfreev(accels);
    }
    g_strfreev(actions);
    EXPECT_GT(checked, 50U);
    for (const auto& d: doubles) {
        ADD_FAILURE() << d;
    }
}

TEST_F(KeyRegistryGtkTest, renameLayerIsCtrlShiftNAndCtrlRIsOnlyRedo) {
    const auto actionsOf = [this](const char* accel) {
        gchar** bound = gtk_application_get_actions_for_accel(app, accel);
        std::vector<std::string> names(bound, bound + g_strv_length(bound));
        g_strfreev(bound);
        return names;
    };
    EXPECT_EQ(actionsOf("<Ctrl>r"), std::vector<std::string>{"win.redo"});
    EXPECT_EQ(actionsOf("<Ctrl><Shift>n"), std::vector<std::string>{"win.layer-rename"});
}
