/*
 * Xournal++
 *
 * Which of the window's accelerators a focused text field keeps. The key presses themselves are covered by the e2e
 * scenario keys.text_field_editing_keys.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/actions/ActionDatabase.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/TextFieldKeys.h"

#include "filesystem.h"

namespace {

class TextFieldKeysGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.TextFieldKeysTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
        }
        window.reset();
        control.reset();
        g_clear_object(&app);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    bool fieldKeeps(const char* accelerator) {
        guint key = 0;
        GdkModifierType mods{};
        EXPECT_TRUE(gtk_accelerator_parse(accelerator, &key, &mods)) << accelerator;
        return xoj::keys::textFieldKeepsAccelerator(app, key, mods);
    }

    void bind(const char* action, const char* accelerator) {
        const char* accels[] = {accelerator, nullptr};
        gtk_application_set_accels_for_action(app, action, accels);
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(TextFieldKeysGtkTest, TheEditingKeysAreTheFields) {
    for (const char* key:
         {"<Ctrl>a", "Delete", "<Ctrl>z", "<Ctrl>y", "<Ctrl><Shift>z", "<Ctrl>x", "<Ctrl>c", "<Ctrl>v"}) {
        EXPECT_TRUE(fieldKeeps(key)) << key;
    }
}

TEST_F(TextFieldKeysGtkTest, OtherShortcutsStayShortcuts) {
    for (const char* key: {"<Ctrl>s", "<Ctrl>f", "<Ctrl>q", "<Ctrl>plus", "<Ctrl>minus", "<Ctrl>Page_Down",
                           "<Shift>Page_Down", "<Ctrl>Home", "<Alt>Left"}) {
        EXPECT_FALSE(fieldKeeps(key)) << key;
    }
}

TEST_F(TextFieldKeysGtkTest, ReboundAndPluginAcceleratorsFollowTheSameRule) {
    // The user moved "select all" to another key: that one is now the field's
    bind("win.select-all", "<Ctrl><Shift>a");
    EXPECT_TRUE(fieldKeeps("<Ctrl><Shift>a"));
    // A plugin on a key that types, or on one of the editing keys: the field comes first
    bind("win.plugin-action-0", "a");
    EXPECT_TRUE(fieldKeeps("a"));
    bind("win.plugin-action-1", "<Shift>b");
    EXPECT_TRUE(fieldKeeps("<Shift>b"));
    bind("win.plugin-action-2", "BackSpace");
    EXPECT_TRUE(fieldKeeps("BackSpace"));
    bind("win.plugin-action-3", "<Ctrl>v");
    EXPECT_TRUE(fieldKeeps("<Ctrl>v"));
    // A plugin on a key of its own keeps it
    bind("win.plugin-action-4", "<Ctrl><Alt>k");
    EXPECT_FALSE(fieldKeeps("<Ctrl><Alt>k"));
    bind("win.plugin-action-5", "F9");
    EXPECT_FALSE(fieldKeeps("F9"));
}

TEST_F(TextFieldKeysGtkTest, EditingIsAPropertyOfTheAction) {
    EXPECT_TRUE(ActionDatabase::isTextEditingAction("win.undo"));
    EXPECT_TRUE(ActionDatabase::isTextEditingAction("win.delete"));
    EXPECT_FALSE(ActionDatabase::isTextEditingAction("win.save"));
    EXPECT_FALSE(ActionDatabase::isTextEditingAction("app.quit"));
    EXPECT_FALSE(ActionDatabase::isTextEditingAction("win.select-tool(uint64 1)"));
    EXPECT_FALSE(ActionDatabase::isTextEditingAction("win.plugin-action-0"));
}

}  // namespace
