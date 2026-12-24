#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>

#include <adwaita.h>
#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/ScrollHandler.h"
#include "control/ToolEnums.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/RecolorParameters.h"
#include "control/settings/Settings.h"
#include "control/tools/CursorSelectionType.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/sidebar/Sidebar.h"
#include "model/Document.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "filesystem.h"

namespace {

int drainMainContext(int maxIterations = 200) {
    int count = 0;
    while (count < maxIterations && g_main_context_iteration(nullptr, false)) {
        ++count;
    }
    return count;
}

/// Bounded wait: some libadwaita versions (e.g. 1.5) finish AdwOverlaySplitView's show/hide on a later frame.
template <typename Pred>
bool waitForMainLoopCondition(Pred&& pred, int timeoutMs = 2500) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        drainMainContext(100);
        if (pred()) {
            return true;
        }
        g_usleep(5'000);
    }
    drainMainContext(100);
    return pred();
}

class Phase1IdleLoopRegressionTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.Phase1IdleLoopRegressionTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setSnapGrid(false);
        control->getSettings()->setSnapRotation(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
        window->show(nullptr);
        drainMainContext();
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
    }

    void TearDown() override {
        if (control) {
            control->clearSelection();
            control->getScheduler()->stop();
            drainMainContext();
        }
        window.reset();
        drainMainContext();
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        drainMainContext();
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
};

TEST_F(Phase1IdleLoopRegressionTest, RotatedSelectionDoesNotSpinIdleLoop) {
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    ASSERT_NE(pageView, nullptr);

    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2);
    stroke->addPoint(Point(100, 100));
    stroke->addPoint(Point(220, 180));
    auto selectionOwner = SelectionFactory::createFromFloatingElement(control.get(), page, page->getSelectedLayer(),
                                                                      pageView, std::move(stroke));
    auto* selection = selectionOwner.get();
    view->setSelection(selectionOwner.release());

    const auto bounds = selection->getRect();
    const double cx = bounds.x + bounds.width / 2.0;
    const double cy = bounds.y + bounds.height / 2.0;
    selection->mouseDown(CURSOR_SELECTION_ROTATE, bounds.x + bounds.width + 20.0, cy);
    selection->mouseMove(cx, cy + 80.0, false, false);
    selection->mouseUp();
    ASSERT_GT(std::abs(selection->getRotation()), 1e-3);

    xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 400), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);

    // First paint creates crBuffer; second paints the cached buffer at non-zero rotation.
    selection->paint(cr.get(), 1.0);
    EXPECT_FALSE(selection->hasPendingRescale());
    selection->paint(cr.get(), 1.0);
    EXPECT_FALSE(selection->hasPendingRescale());
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);

    // In the shown window the idle loop settles as well: its frames paint at the zoom of the view.
    EXPECT_TRUE(waitForMainLoopCondition([&]() { return !selection->hasPendingRescale(); }));
    // From here on this test is the only one who paints the selection. A frame of the window in between would leave a
    // buffer for the zoom of the view behind, which the next paint has to replace.
    gtk_widget_set_visible(GTK_WIDGET(control->getGtkWindow()), false);

    // Sub-pixel zoomed paint must clamp surface dimensions >= 1 and avoid 0-division / NaN.
    selection->paint(cr.get(), 1e-4);
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
    EXPECT_LT(drainMainContext(), 200);
    // After the scheduled rescale idle clears crBuffer, re-painting at tiny zoom must settle cleanly.
    selection->paint(cr.get(), 1e-4);
    EXPECT_FALSE(selection->hasPendingRescale());
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);

    const auto paintRange = selection->getPaintBoundsInView();
    EXPECT_TRUE(paintRange.isValid());
    EXPECT_GT(paintRange.getWidth(), 0.0);
    EXPECT_GT(paintRange.getHeight(), 0.0);
}

TEST_F(Phase1IdleLoopRegressionTest, SelectionBufferFollowsTheSurfaceScale) {
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    ASSERT_NE(pageView, nullptr);

    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(2);
    stroke->setColor(Colors::black);
    stroke->addPoint(Point(100, 100));
    stroke->addPoint(Point(220, 180));
    auto selectionOwner = SelectionFactory::createFromFloatingElement(control.get(), page, page->getSelectedLayer(),
                                                                      pageView, std::move(stroke));
    auto* selection = selectionOwner.get();
    view->setSelection(selectionOwner.release());

    // A target with two device pixels per unit, as on a HiDPI output; the buffer is made for the given grid
    auto solidPixels = [&](double surfaceScale) {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 600), xoj::util::adopt);
        cairo_surface_set_device_scale(surf.get(), 2, 2);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        cairo_set_source_rgb(cr.get(), 1, 1, 1);  // paper
        cairo_paint(cr.get());
        selection->paint(cr.get(), 1.0, xoj::view::DeviceGrid{surfaceScale, 0.0, 0.0});
        cairo_surface_flush(surf.get());
        const auto* data = cairo_image_surface_get_data(surf.get());
        const int stride = cairo_image_surface_get_stride(surf.get());
        int solid = 0;
        for (int y = 0; y < 600; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
            for (int x = 0; x < 800; ++x) {
                // Black ink below the translucent selection tint: the green channel of it stays low
                solid += ((row[x] >> 8) & 0xff) < 80;
            }
        }
        return solid;
    };

    const int coarse = solidPixels(1.0);
    const int sharp = solidPixels(2.0);  // the window moved to a monitor with another scale
    EXPECT_GT(coarse, 0);
    EXPECT_GT(sharp, coarse * 11 / 10);
    EXPECT_EQ(solidPixels(1.0), coarse);
}

TEST_F(Phase1IdleLoopRegressionTest, WideSelectionIsPaintedOnAScaledSurface) {
    auto* view = window->getXournal();
    auto* pageView = view->getViewFor(0);
    ASSERT_NE(pageView, nullptr);

    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(10);
    stroke->setColor(Colors::black);
    stroke->addPoint(Point(100, 100));
    stroke->addPoint(Point(20100, 100));
    auto selectionOwner = SelectionFactory::createFromFloatingElement(control.get(), page, page->getSelectedLayer(),
                                                                      pageView, std::move(stroke));
    auto* selection = selectionOwner.get();
    view->setSelection(selectionOwner.release());

    // At two pixels per unit it is wider than a cairo image can be
    xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 400, 200), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), 1, 1, 1);
    cairo_paint(cr.get());
    selection->paint(cr.get(), 1.0, xoj::view::DeviceGrid{2.0, 0.0, 0.0});
    cairo_surface_flush(surf.get());
    const auto* row = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surf.get()) +
                                                        100 * cairo_image_surface_get_stride(surf.get()));
    EXPECT_LT((row[300] >> 8) & 0xff, 80U) << "the stroke is not painted";
}

TEST_F(Phase1IdleLoopRegressionTest, HiddenSidebarScrollToPreviewDoesNotSpinIdleLoop) {
    auto* gtkSettings = gtk_settings_get_default();
    gboolean prevAnimations = TRUE;
    g_object_get(gtkSettings, "gtk-enable-animations", &prevAnimations, nullptr);
    g_object_set(gtkSettings, "gtk-enable-animations", FALSE, nullptr);

    window->setSidebarVisible(false);
    // The regression needs an unmapped sidebar. Recent libadwaita unmaps it promptly; libadwaita 1.5 (Ubuntu 24.04)
    // keeps it mapped in a headless compositor. The idle-loop check below still runs in both cases.
    if (!waitForMainLoopCondition([&]() { return !gtk_widget_get_mapped(window->get("sidebar")); })) {
        std::cout << "[   NOTE   ] libadwaita kept the hidden sidebar mapped; unmapped-sidebar path not exercised\n";
    }

    control->insertNewPage(1);
    control->insertNewPage(2);
    control->getScrollHandler()->scrollToPage(2);
    control->firePageSelected(2);
    control->firePageChanged(0);

    // Must not spin g_idle_add(scrollToPreviewCallback) while AdwOverlaySplitView keeps the sidebar unmapped.
    EXPECT_LT(drainMainContext(), 200);

    window->setSidebarVisible(true);
    ASSERT_TRUE(waitForMainLoopCondition([&]() { return gtk_widget_get_mapped(window->get("sidebar")) != FALSE; }));

    g_object_set(gtkSettings, "gtk-enable-animations", prevAnimations, nullptr);
}

TEST_F(Phase1IdleLoopRegressionTest, SidebarPreviewRecolorAndTeardownSafe) {
    RecolorParameters params;
    params.recolorizeSidebarMiniatures = true;
    params.recolor = Recolor(ColorU8{0xff, 0xff, 0xff}, ColorU8{0x1e, 0x1e, 0x2e});
    control->getSettings()->setRecolorParameters(std::move(params));

    window->setSidebarVisible(true);
    control->getSidebar()->setSelectedTab(2);
    control->getSidebar()->setSelectedTab(1);
    control->firePageChanged(0);
    EXPECT_LT(drainMainContext(), 200);

    // Switch tabs again and tear down immediately while layout/scroll idles may still be queued.
    control->getSidebar()->setSelectedTab(2);
}

}  // namespace
