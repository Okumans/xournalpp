/*
 * Xournal++
 *
 * GTK4 integration tests for the width of the sidebar: limits, keyboard, double click and what is kept.
 *
 * @license GNU GPLv2 or later
 */

#include <adwaita.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/MainWindow.h"
#include "gui/sidebar/SidebarResizer.h"
#include "util/PathUtil.h"

#include "SidebarGtkFixture.h"

namespace {

using namespace xoj::sidebar_test;

class SidebarResizerGtkTest: public SidebarGtkFixture {
protected:
    int shownWidth() const { return gtk_widget_get_width(shown("sidebar")); }
    int savedWidth() const { return control->getSettings()->getSidebarWidth(); }
    AdwOverlaySplitView* splitView() const { return ADW_OVERLAY_SPLIT_VIEW(window->get("splitView")); }
    int windowWidth() const { return gtk_widget_get_width(GTK_WIDGET(splitView())); }

    /// The compositor of the tests sets the size of the window, so its content is made smaller
    void makeWindow(int width) {
        GtkWidget* content = window->get("mainBreakpointBin");
        gtk_widget_set_margin_end(content, gtk_widget_get_width(GTK_WIDGET(control->getGtkWindow())) - width);
        ASSERT_TRUE(waitFor([this, width]() { return windowWidth() == width; }));
        runMainLoop();  // The breakpoints and animations that follow the new size
    }

    void press(guint key) {
        pressKey(window->get("sidebarResizeHandle"), key);
        runMainLoop(250);
    }
    void doubleClick() {
        const auto click = findController(window->get("sidebarResizeHandle"), GTK_TYPE_GESTURE_CLICK);
        ASSERT_TRUE(click);
        g_signal_emit_by_name(click.controller, "released", 2, 2.0, 2.0);
        runMainLoop(250);
    }
};

TEST_F(SidebarResizerGtkTest, savedWidthIsShownOnBothSides) {
    for (const bool right: {false, true}) {
        control->getSettings()->setSidebarOnRight(right);
        for (const int width: {180, 333, 480}) {
            setWidth(width);
            EXPECT_EQ(shownWidth(), width);
        }
    }
}

TEST_F(SidebarResizerGtkTest, widthDoesNotDependOnTheTextScale) {
    int dpi = 0;
    g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, nullptr);
    setWidth(300);
    g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", dpi * 3 / 2, nullptr);
    runMainLoop(250);
    EXPECT_EQ(shownWidth(), 300);
    g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", dpi, nullptr);
    runMainLoop();
}

TEST_F(SidebarResizerGtkTest, tooWideOrTooNarrowIsLimitedOnScreenOnly) {
    setWidth(windowWidth() + 500);
    EXPECT_EQ(shownWidth(), windowWidth() / 2);
    EXPECT_EQ(savedWidth(), windowWidth() + 500);

    setWidth(60);
    EXPECT_EQ(shownWidth(), SidebarResizer::MIN_WIDTH);
}

/// A session without GNOME's desktop schemas and without a portal leaves GTK's DPI unset
class SidebarWithoutDpiGtkTest: public SidebarResizerGtkTest {
protected:
    void SetUp() override {
        if (gtk_init_check() && gdk_display_get_default() != nullptr) {
            g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &dpi, nullptr);
            g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", -1, nullptr);
        }
        SidebarResizerGtkTest::SetUp();
    }
    void TearDown() override {
        SidebarResizerGtkTest::TearDown();
        if (dpi > 0) {
            g_object_set(gtk_settings_get_default(), "gtk-xft-dpi", dpi, nullptr);
        }
    }
    int dpi = 0;
};

TEST_F(SidebarWithoutDpiGtkTest, aNarrowWindowStillGetsTheNarrowLayout) {
    int current = 0;
    g_object_get(gtk_settings_get_default(), "gtk-xft-dpi", &current, nullptr);
    EXPECT_GT(current, 0);
    makeWindow(500);
    EXPECT_TRUE(adw_overlay_split_view_get_collapsed(splitView()));
}

TEST_F(SidebarResizerGtkTest, widthFollowsTheSizeOfTheWindow) {
    const int full = windowWidth();
    const int wide = full / 2 - 20;
    setWidth(wide);
    ASSERT_EQ(shownWidth(), wide);

    makeWindow(900);
    EXPECT_FALSE(adw_overlay_split_view_get_collapsed(splitView()));
    EXPECT_EQ(shownWidth(), 450);

    // How narrow the content gets depends on the fonts
    int contentMin = 0;
    int binMin = 0;
    gtk_widget_measure(window->get("toolbarView"), GTK_ORIENTATION_HORIZONTAL, -1, &contentMin, nullptr, nullptr,
                       nullptr);
    gtk_widget_measure(window->get("mainBreakpointBin"), GTK_ORIENTATION_HORIZONTAL, -1, &binMin, nullptr, nullptr,
                       nullptr);
    const int narrowest = std::max(contentMin, binMin - gtk_widget_get_margin_end(window->get("mainBreakpointBin")));

    // The sidebar lies over the canvas and leaves a part of it free
    for (const int narrow: {680, 500, narrowest}) {
        makeWindow(narrow);
        EXPECT_TRUE(adw_overlay_split_view_get_collapsed(splitView())) << narrow;
        EXPECT_EQ(shownWidth(), SidebarResizer::MAX_OVERLAY_WIDTH) << narrow;
    }

    makeWindow(full);
    EXPECT_FALSE(adw_overlay_split_view_get_collapsed(splitView()));
    EXPECT_EQ(shownWidth(), wide);
    EXPECT_EQ(savedWidth(), wide);
}

TEST_F(SidebarResizerGtkTest, hidingClosingAndTabsKeepTheWidth) {
    const int wide = windowWidth() + 100;
    setWidth(wide);
    showTab(LAYERS_TAB);
    window->setSidebarVisible(false);
    ASSERT_TRUE(waitFor([this] { return !gtk_widget_get_mapped(window->get("sidebar")); }));
    window->setSidebarVisible(true);
    waitFor([this] { return shownWidth() == windowWidth() / 2; });
    runMainLoop();  // and must stay there while the sidebar slides in
    EXPECT_EQ(shownWidth(), windowWidth() / 2);

    control->saveSettings();
    Settings nextStart(Util::getConfigFile("settings.xml"));
    nextStart.load();
    EXPECT_EQ(nextStart.getSidebarWidth(), wide);
}

TEST_F(SidebarResizerGtkTest, arrowKeysMoveTheEdge) {
    setWidth(300);
    press(GDK_KEY_Right);
    EXPECT_EQ(shownWidth(), 310);
    EXPECT_EQ(savedWidth(), 310);
    press(GDK_KEY_Left);
    press(GDK_KEY_Left);
    EXPECT_EQ(shownWidth(), 290);

    // The edge is on the other side: the keys still move it where they point to
    control->getSettings()->setSidebarOnRight(true);
    setWidth(300);
    press(GDK_KEY_Right);
    EXPECT_EQ(shownWidth(), 290);
    press(GDK_KEY_Left);
    EXPECT_EQ(shownWidth(), 300);
}

TEST_F(SidebarResizerGtkTest, keysStopAtTheLimits) {
    setWidth(300);
    press(GDK_KEY_Home);
    EXPECT_EQ(shownWidth(), SidebarResizer::MIN_WIDTH);
    press(GDK_KEY_Left);
    EXPECT_EQ(savedWidth(), SidebarResizer::MIN_WIDTH);
    press(GDK_KEY_End);
    EXPECT_EQ(shownWidth(), windowWidth() / 2);
    press(GDK_KEY_Right);
    EXPECT_EQ(savedWidth(), windowWidth() / 2);
}

TEST_F(SidebarResizerGtkTest, doubleClickRestoresTheDefaultWidth) {
    setWidth(400);
    doubleClick();
    EXPECT_EQ(shownWidth(), Settings::DEFAULT_SIDEBAR_WIDTH);
    EXPECT_EQ(savedWidth(), Settings::DEFAULT_SIDEBAR_WIDTH);
}

TEST_F(SidebarResizerGtkTest, handleIsASeparatorTheKeyboardReaches) {
    GtkWidget* handle = shown("sidebarResizeHandle");
    EXPECT_EQ(gtk_accessible_get_accessible_role(GTK_ACCESSIBLE(handle)), GTK_ACCESSIBLE_ROLE_SEPARATOR);
    EXPECT_TRUE(gtk_widget_grab_focus(handle));
    EXPECT_EQ(gtk_window_get_focus(control->getGtkWindow()), handle);
}

}  // namespace
