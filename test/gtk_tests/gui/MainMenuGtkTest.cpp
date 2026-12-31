/*
 * Xournal++
 *
 * The popover of the main menu is built when it is opened first, and shows the menu as it is then. Its accelerators
 * work from the start.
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
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/menus/menubar/Menubar.h"

#include "WaitFor.h"

namespace {

class MainMenuGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.MainMenuGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        ASSERT_TRUE(xoj::test::waitFor([&] { return gtk_widget_get_mapped(GTK_WIDGET(button())); }));
    }

    void TearDown() override {
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        g_clear_object(&app);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    GtkMenuButton* button() { return GTK_MENU_BUTTON(window->get("primaryMenuButton")); }

    bool menuIsOpen() {
        GtkPopover* popover = gtk_menu_button_get_popover(button());
        return popover && gtk_widget_get_mapped(GTK_WIDGET(popover));
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

}  // namespace

TEST_F(MainMenuGtkTest, thePopoverIsBuiltWhenItIsOpenedFirst) {
    xoj::test::runMainLoop();
    EXPECT_EQ(gtk_menu_button_get_popover(button()), nullptr);
    EXPECT_TRUE(gtk_widget_get_sensitive(GTK_WIDGET(button())));

    control->getActionDatabase()->fireActivateAction(Action::MAIN_MENU);
    ASSERT_TRUE(xoj::test::waitFor([&] { return menuIsOpen(); }));
    GtkPopover* popover = gtk_menu_button_get_popover(button());
    ASSERT_TRUE(GTK_IS_POPOVER_MENU(popover));
    EXPECT_EQ(gtk_popover_menu_get_menu_model(GTK_POPOVER_MENU(popover)), window->getMenubar()->getModel());

    gtk_menu_button_popdown(button());
    ASSERT_TRUE(xoj::test::waitFor([&] { return !menuIsOpen(); }));
    control->getActionDatabase()->fireActivateAction(Action::MAIN_MENU);
    ASSERT_TRUE(xoj::test::waitFor([&] { return menuIsOpen(); }));
    EXPECT_EQ(gtk_menu_button_get_popover(button()), popover) << "One popover is enough";
}

TEST_F(MainMenuGtkTest, theAcceleratorsOfTheMenuWorkBeforeItIsOpened) {
    gchar** accels = gtk_application_get_accels_for_action(app, "win.new-file");
    EXPECT_NE(accels[0], nullptr);
    g_strfreev(accels);
}
