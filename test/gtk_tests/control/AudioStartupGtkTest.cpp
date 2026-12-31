/*
 * Xournal++
 *
 * The sound devices are looked for after the window is on the screen. If audio does not work, its controls go away, as
 * if the program had never offered them. No sound device is involved.
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"  // for ENABLE_AUDIO
#ifdef ENABLE_AUDIO

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/AudioController.h"
#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/menus/menubar/Menubar.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"

#include "WaitFor.h"

namespace {

/// Whether an item of the menu or of one of its submenus carries `action` and, if `target` is given, that target
bool menuHas(GMenuModel* model, const std::string& action, int target = -1) {
    for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
        for (const char* link: {G_MENU_LINK_SECTION, G_MENU_LINK_SUBMENU}) {
            GMenuModel* child = g_menu_model_get_item_link(model, i, link);
            if (child) {
                const bool found = menuHas(child, action, target);
                g_object_unref(child);
                if (found) {
                    return true;
                }
            }
        }
        gchar* name = nullptr;
        if (!g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_ACTION, "s", &name)) {
            continue;
        }
        bool match = action == name;
        g_free(name);
        if (match && target >= 0) {
            guint64 value = 0;
            match = g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_TARGET, "t", &value) &&
                    value == static_cast<guint64>(target);
        }
        if (match) {
            return true;
        }
    }
    return false;
}

class AudioStartupGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.AudioStartupGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
    }

    void start(bool audioWorks) {
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->setAudioSystemInitializer([this, audioWorks]() -> std::shared_ptr<void> {
            ++looks;
            if (!audioWorks) {
                throw std::runtime_error("no sound here");
            }
            return {};
        });
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), false);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        EXPECT_EQ(looks, 0) << "The window was built by looking for the sound devices";
        window->show(nullptr);
    }

    void TearDown() override {
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        g_clear_object(&app);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    GMenuModel* menu() { return window->getMenubar()->getModel(); }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::atomic<int> looks{0};
};

constexpr int PLAY_OBJECT = 11;  // As in mainmenubar.xml

}  // namespace

TEST_F(AudioStartupGtkTest, theDevicesAreLookedForOnceTheWindowIsUp) {
    start(true);
    ASSERT_TRUE(xoj::test::waitFor([&] { return looks == 1; }));
    ASSERT_NE(control->getAudioController(), nullptr);
    EXPECT_TRUE(menuHas(menu(), "win.audio-record"));
    EXPECT_TRUE(menuHas(menu(), "win.select-tool", PLAY_OBJECT));
}

TEST_F(AudioStartupGtkTest, audioWhichDoesNotWorkTakesItsControlsAway) {
    start(false);
    ASSERT_TRUE(xoj::test::waitFor([&] { return control->getAudioController() == nullptr; }));
    EXPECT_EQ(looks, 1);
    EXPECT_FALSE(menuHas(menu(), "win.audio-record"));
    EXPECT_FALSE(menuHas(menu(), "win.audio-seek-backwards"));
    EXPECT_FALSE(menuHas(menu(), "win.select-tool", PLAY_OBJECT));
    EXPECT_TRUE(menuHas(menu(), "win.select-tool", 13)) << "The other tools stay";
}

#endif
