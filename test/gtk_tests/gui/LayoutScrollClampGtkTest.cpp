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
#include <set>
#include <string>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/scroll/ScrollHandling.h"
#include "model/Document.h"

#include "WaitFor.h"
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
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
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
        xoj::test::waitFor([this] { return gtk_widget_get_width(window->getXournal()->getWidget()) > 0; });
        pump();
    }

    /// Three pages of 200x260 points. Neither the size of the screen nor its resolution matters to them
    void makeSmallPages() {
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom100Value(1);
        control->getPageBackgroundChangeController()->insertNewPage(1, true);
        control->getPageBackgroundChangeController()->insertNewPage(2, true);
        auto* doc = control->getDocument();
        ASSERT_EQ(doc->getPageCount(), 3U);
        control->getPageController().setPageSize({doc->getPage(0), doc->getPage(1), doc->getPage(2)}, {200, 260});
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

/// "Add a page when scrolling to the end" is about the user scrolling. A layout that shrinks under a view at its end
/// moves the scroll position too, but must not add a page.
TEST_F(LayoutScrollClampGtkTest, aShrinkingLayoutAddsNoPage) {
    Settings* settings = control->getSettings();
    XournalView* xournal = window->getXournal();
    GtkAdjustment* vadj = xournal->getScrollHandling()->getVertical();
    const int height = gtk_widget_get_height(xournal->getWidget());
    ASSERT_GT(height, 0);
    settings->setAddVerticalSpace(true);
    settings->setAddVerticalSpaceAmountAbove(height);
    settings->setAddVerticalSpaceAmountBelow(height);
    xournal->layoutPages();
    const double maximum = gtk_adjustment_get_upper(vadj) - gtk_adjustment_get_page_size(vadj);
    xournal->getLayout()->scrollAbs(0, maximum);
    ASSERT_DOUBLE_EQ(gtk_adjustment_get_value(vadj), maximum);
    ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
    settings->setEmptyLastPageAppend(EmptyLastPageAppendType::OnScrollToEndOfLastPage);

    settings->setAddVerticalSpace(false);
    xournal->layoutPages();
    EXPECT_LT(gtk_adjustment_get_value(vadj), maximum);
    EXPECT_EQ(control->getDocument()->getPageCount(), 1U);
}

/// The same while a page is being deleted, where adding one would also happen in the middle of the deletion.
TEST_F(LayoutScrollClampGtkTest, deletingTheLastPageAddsNoPage) {
    XournalView* xournal = window->getXournal();
    GtkAdjustment* vadj = xournal->getScrollHandling()->getVertical();
    control->getPageBackgroundChangeController()->insertNewPage(1, true);
    control->getPageBackgroundChangeController()->insertNewPage(2, true);
    pump();
    ASSERT_EQ(control->getDocument()->getPageCount(), 3U);
    xournal->getLayout()->scrollAbs(0, gtk_adjustment_get_upper(vadj));
    pump();
    ASSERT_EQ(control->getCurrentPageNo(), 2U);
    control->getSettings()->setEmptyLastPageAppend(EmptyLastPageAppendType::OnScrollToEndOfLastPage);

    control->getPageController().deletePages(control->getPageController().selectedPages());
    pump();
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

/// Pages of the same size which all fit into the view are seen equally much. The rounding of their positions must not
/// decide which one is the current page.
TEST_F(LayoutScrollClampGtkTest, theCurrentPageStaysWhenAllPagesAreSeen) {
    makeSmallPages();
    XournalView* xournal = window->getXournal();
    Layout* layout = xournal->getLayout();
    ZoomControl* zoom = control->getZoomControl();
    control->getSettings()->setViewColumns(3);  // side by side, which leaves room for many zooms
    xournal->layoutPages();

    std::set<double> zooms;
    for (int step = 0; step < 40; ++step) {
        zoom->setZoom(0.4 + 0.0013 * step);
        pump();
        ASSERT_LE(layout->getTotalPixelHeight(), gtk_widget_get_height(xournal->getWidget()));
        ASSERT_LE(layout->getTotalPixelWidth(), gtk_widget_get_width(xournal->getWidget()));
        zooms.insert(zoom->getZoom());
        for (size_t page = 0; page < 3; ++page) {
            xournal->scrollTo(page);
            layout->updateVisibility();
            EXPECT_EQ(control->getCurrentPageNo(), page) << "zoom " << zoom->getZoom();
        }
    }
    EXPECT_EQ(zooms.size(), 40U);
}

/// A page of which more is seen still becomes the current one.
TEST_F(LayoutScrollClampGtkTest, thePageSeenMostIsTheCurrentOne) {
    makeSmallPages();
    XournalView* xournal = window->getXournal();
    control->getZoomControl()->setZoom(4);
    pump();
    xournal->scrollTo(0);
    pump();
    ASSERT_EQ(control->getCurrentPageNo(), 0U);
    xournal->getLayout()->scrollAbs(0, xournal->getLayout()->getPixelCoordinatesOfEntry(1).y);
    pump();
    EXPECT_EQ(control->getCurrentPageNo(), 1U);
}

/// Passing page 0 to updateZoomFitValue() computes fit-width for page 0, not for the current page.
TEST_F(LayoutScrollClampGtkTest, updateZoomFitValueForPageZeroUsesPageZero) {
    XournalView* xournal = window->getXournal();
    ZoomControl* zoom = control->getZoomControl();
    zoom->setZoomFitMode(false);
    zoom->setZoom100Value(1);
    control->getPageBackgroundChangeController()->insertNewPage(1, true);
    auto* doc = control->getDocument();
    ASSERT_EQ(doc->getPageCount(), 2U);
    control->getPageController().setPageSize({doc->getPage(0)}, {1000, 600});
    control->getPageController().setPageSize({doc->getPage(1)}, {400, 600});
    pump();

    xournal->scrollTo(1);
    pump();
    ASSERT_EQ(xournal->getCurrentPage(), 1U);

    ASSERT_TRUE(zoom->updateZoomFitValue(1));
    const double fitPage1 = zoom->getZoomFitValue();
    ASSERT_TRUE(zoom->updateZoomFitValue(0));
    const double fitPage0 = zoom->getZoomFitValue();
    EXPECT_LT(fitPage0, fitPage1 * 0.7) << "page 0 is much wider than page 1";

    // Without an argument, it uses the current page (page 1)
    ASSERT_TRUE(zoom->updateZoomFitValue());
    EXPECT_DOUBLE_EQ(zoom->getZoomFitValue(), fitPage1);
}

}  // namespace
