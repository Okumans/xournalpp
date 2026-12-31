/*
 * Xournal++
 *
 * The page is fitted to the window before the first frame: what is painted first does not jump afterwards.
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/XournalView.h"
#include "gui/scroll/ScrollHandling.h"

#include "WaitFor.h"

namespace {

struct Start {
    bool sidebar;
    int width;
    int height;
    bool document;
    bool toolbar = true;
    bool maximized = false;
};

class FirstFrameZoomGtkTest: public ::testing::TestWithParam<Start> {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.FirstFrameZoomGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
    }

    void TearDown() override {
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        g_clear_object(&app);
        while (g_main_context_iteration(nullptr, false)) {}
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

class WidePageGtkTest: public FirstFrameZoomGtkTest {};

struct Frame {
    double zoom;
    int inset;
};

}  // namespace

TEST_P(FirstFrameZoomGtkTest, theZoomOfTheFirstFrameStays) {
    const Start start = GetParam();
    control = std::make_unique<Control>(G_APPLICATION(app), &paths);
    Settings* settings = control->getSettings();
    settings->setAutosaveEnabled(false);
    settings->setSidebarVisible(start.sidebar);
    settings->setMainWndSize(start.width, start.height);
    settings->setMainWndMaximized(start.maximized);
    settings->setToolbarVisible(start.toolbar);
    window = std::make_unique<MainWindow>(&paths, control.get(), app);
    control->initWindow(window.get(), true);
    window->populate(&paths);
    if (start.maximized) {
        gtk_window_maximize(GTK_WINDOW(window->getWindow()));
    }
    window->show(nullptr);
    // As at the start of the program: the document is opened after the window is presented, before it is painted
    fs::path document;
    if (start.document) {
        document = fs::path(PROJECT_SOURCE_DIR) / "test" / "files" / "load" / "pages.xopp";
        ASSERT_TRUE(fs::exists(document));
    }
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(document, false, -1, [](bool) {});

    std::vector<Frame> frames;
    struct Watch {
        std::vector<Frame>* frames;
        FirstFrameZoomGtkTest* test;
        Control* control;
        MainWindow* window;
    } watch{&frames, this, control.get(), window.get()};
    GdkFrameClock* clock = gtk_widget_get_frame_clock(GTK_WIDGET(window->getWindow()));
    ASSERT_NE(clock, nullptr);
    const gulong handler = g_signal_connect(clock, "after-paint", G_CALLBACK(+[](GdkFrameClock*, gpointer data) {
                                                auto* w = static_cast<Watch*>(data);
                                                // A canvas which is still hidden shows no zoom
                                                if (gtk_widget_get_opacity(w->window->getXournal()->getWidget()) > 0) {
                                                    w->frames->push_back({w->control->getZoomControl()->getZoom(),
                                                                          w->window->getLayout()->getLeftInset()});
                                                }
                                            }),
                                            &watch);
    ASSERT_TRUE(xoj::test::waitFor([&] { return !frames.empty(); }));
    xoj::test::runMainLoop(400);
    g_signal_handler_disconnect(clock, handler);

    const Frame last{control->getZoomControl()->getZoom(), window->getLayout()->getLeftInset()};
    for (size_t i = 0; i < frames.size(); ++i) {
        EXPECT_DOUBLE_EQ(frames[i].zoom, last.zoom) << "frame " << i;
        EXPECT_EQ(frames[i].inset, last.inset) << "frame " << i;
    }
}

/// Wider than the window: going to a page puts its left edge beside the floating palette, not below it
TEST_F(WidePageGtkTest, aPageWiderThanTheWindowStartsBesideThePalette) {
    control = std::make_unique<Control>(G_APPLICATION(app), &paths);
    control->getSettings()->setAutosaveEnabled(false);
    control->getSettings()->setSidebarVisible(false);
    control->getSettings()->setMainWndSize(680, 700);
    window = std::make_unique<MainWindow>(&paths, control.get(), app);
    control->initWindow(window.get(), true);
    window->populate(&paths);
    window->show(nullptr);
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(
            fs::path(PROJECT_SOURCE_DIR) / "test" / "files" / "load" / "pages.xopp", false, -1, [](bool) {});
    xoj::test::runMainLoop(400);

    Layout* layout = window->getLayout();
    ASSERT_GT(layout->getLeftInset(), 0) << "The palette is shown";
    control->getZoomControl()->setZoomFitMode(false);
    control->getZoomControl()->setZoom(4 * control->getZoomControl()->getZoom100Value());
    xoj::test::runMainLoop(200);
    GtkAdjustment* horizontal = window->getXournal()->getScrollHandling()->getHorizontal();
    for (size_t page: {size_t(0), size_t(1)}) {
        gtk_adjustment_set_value(horizontal, gtk_adjustment_get_upper(horizontal));
        window->getXournal()->scrollTo(page);
        const double left = layout->getPixelCoordinatesOfEntry(page).x - gtk_adjustment_get_value(horizontal);
        EXPECT_GE(left, layout->getLeftInset()) << "page " << page;
        EXPECT_LT(left, layout->getLeftInset() + 20) << "page " << page;
    }
}

INSTANTIATE_TEST_SUITE_P(, FirstFrameZoomGtkTest,
                         ::testing::Values(Start{false, 1280, 720, false}, Start{true, 1280, 720, false},
                                           Start{false, 900, 1000, false}, Start{false, 1280, 720, true},
                                           Start{true, 1100, 700, true}, Start{false, 560, 700, false},
                                           Start{false, 1280, 720, true, false}, Start{true, 680, 700, true},
                                           Start{false, 700, 500, true, true, true}),
                         [](const auto& info) {
                             return std::string(info.param.sidebar ? "sidebar" : "noSidebar") + "_" +
                                    std::to_string(info.param.width) + "x" + std::to_string(info.param.height) +
                                    (info.param.document ? "_document" : "") +
                                    (info.param.toolbar ? "" : "_noToolbar") +
                                    (info.param.maximized ? "_maximized" : "");
                         });
