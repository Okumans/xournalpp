/*
 * Xournal++
 *
 * GTK integration test: the scroll position follows a layout that became smaller.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/scroll/ScrollHandling.h"

#include "filesystem.h"

namespace {

class LayoutScrollClampGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.LayoutClampTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        pumpUntilAllocated();
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
            pump();
        }
        if (window) {
            gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
            gtk_widget_set_visible(window->getWindow(), false);
            pump();
        }
        window.reset();
        control.reset();
        g_clear_object(&app);
        pump();
    }

    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }

    void pumpUntilAllocated() {
        const gint64 end = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
        while (gtk_widget_get_width(window->getXournal()->getWidget()) == 0 && g_get_monotonic_time() < end) {
            g_main_context_iteration(nullptr, false);
        }
        pump();
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

/// Entering presentation mode scrolls before the floating palette has hidden: when its inset then goes, the content
/// shrinks and the old scroll position would leave the page off center.
TEST_F(LayoutScrollClampGtkTest, scrollPositionIsClampedWhenTheInsetGoes) {
    Layout* layout = window->getXournal()->getLayout();
    GtkAdjustment* hadj = window->getXournal()->getScrollHandling()->getHorizontal();
    const int width = gtk_widget_get_width(window->getXournal()->getWidget());
    ASSERT_GT(width, 0);
    // A zoom fit would relayout when the inset changes and hide the problem; presentation mode has no such relayout
    control->getZoomControl()->setZoomFitMode(false);

    layout->setLeftInset(width);  // makes the content wider than the view
    const double maximum = gtk_adjustment_get_upper(hadj) - gtk_adjustment_get_page_size(hadj);
    ASSERT_GT(maximum, 0);
    layout->scrollAbs(maximum, 0);
    ASSERT_DOUBLE_EQ(gtk_adjustment_get_value(hadj), maximum);

    layout->setLeftInset(0);
    EXPECT_LE(gtk_adjustment_get_value(hadj),
              std::max(0.0, gtk_adjustment_get_upper(hadj) - gtk_adjustment_get_page_size(hadj)));
}

}  // namespace
