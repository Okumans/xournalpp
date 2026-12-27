/*
 * Xournal++
 *
 * Phase D2 GTK4 integration tests for std::optional getVisibleRect(),
 * unified LayoutMapper Presentation Mode policy, and Shadow GPU nodes.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/Shadow.h"
#include "gui/XournalView.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "util/Rectangle.h"
#include "util/Util.h"

#include "filesystem.h"

namespace {

class PhaseD2ViewLayoutTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.PhaseD2ViewLayoutTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        auto* settings = control->getSettings();
        settings->setAutosaveEnabled(false);
        settings->setDrawDirModsEnabled(false);
        settings->setSnapGrid(false);
        settings->setSnapRotation(false);
        settings->setShowPageShadow(true);
        settings->setPresentationMode(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        ASSERT_TRUE(control->getCurrentPage());
        window->show(nullptr);
        pump(150);
        control->getScheduler()->start();
    }

    void TearDown() override {
        if (control) {
            control->getSettings()->setPresentationMode(false);
            control->clearSelection();
            control->getScheduler()->stop();
            pump(0);
        }
        if (window) {
            gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
            gtk_widget_set_visible(window->getWindow(), false);
            pump(50);
        }
        window.reset();
        pump(0);
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
        pump(0);
    }

    static void pump(int ms) {
        const gint64 end = g_get_monotonic_time() + ms * 1000;
        do {
            while (g_main_context_iteration(nullptr, false)) {}
            if (ms) {
                g_usleep(5000);
            }
        } while (g_get_monotonic_time() < end);
    }

    GtkWidget* canvas() const { return window->getXournal()->getWidget(); }

    void renderCanvasSnapshot() const {
        GtkWidget* w = canvas();
        const int scale = std::max(1, gtk_widget_get_scale_factor(w));
        GtkSnapshot* snapshot = gtk_snapshot_new();
        gtk_snapshot_scale(snapshot, static_cast<float>(scale), static_cast<float>(scale));
        GTK_WIDGET_GET_CLASS(w)->snapshot(w, snapshot);
        GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
        gsk_render_node_unref(node);
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(PhaseD2ViewLayoutTest, GetVisibleRectReturnsOptionalByValue) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    control->getPageBackgroundChangeController()->insertNewPage(2);
    control->getZoomControl()->setZoomFitMode(false);
    control->getZoomControl()->setZoom(1.0);
    control->getScrollHandler()->scrollToPage(0);
    pump(150);

    auto* xv = window->getXournal();
    EXPECT_EQ(xv->getVisibleRect(npos), std::nullopt);
    EXPECT_EQ(xv->getVisibleRect(99), std::nullopt);
    EXPECT_EQ(xv->getVisibleRect(static_cast<const XojPageView*>(nullptr)), std::nullopt);

    const std::optional<xoj::util::Rectangle<double>> rect0 = xv->getVisibleRect(size_t{0});
    ASSERT_TRUE(rect0.has_value());
    EXPECT_GT(rect0->width, 0.0);
    EXPECT_GT(rect0->height, 0.0);

    // Page 2 is offscreen at zoom 1.0 when scrolled to page 0.
    EXPECT_FALSE(xv->getViewFor(2)->isVisible());
    EXPECT_EQ(xv->getVisibleRect(2), std::nullopt);
    EXPECT_EQ(gtk_xournal_get_visible_area(canvas(), xv->getViewFor(2)), std::nullopt);
}

TEST_F(PhaseD2ViewLayoutTest, PresentationModeUnifiesLayoutMapperVisibilityAndSnapshot) {
    control->getPageBackgroundChangeController()->insertNewPage(1);
    control->getPageBackgroundChangeController()->insertNewPage(2);
    control->getScrollHandler()->scrollToPage(0);
    pump(150);

    auto* xv = window->getXournal();
    auto* layout = xv->getLayout();
    ASSERT_FALSE(layout->isPresentationMode());
    ASSERT_EQ(layout->getPresentedPage(), std::nullopt);

    // Enter Presentation Mode on page 0.
    control->setViewPresentationMode(true);
    pump(150);

    EXPECT_TRUE(layout->isPresentationMode());
    EXPECT_EQ(layout->getPresentedPage(), 0U);
    EXPECT_EQ(layout->getVisiblePages(), (std::vector<size_t>{0}));
    EXPECT_TRUE(xv->getViewFor(0)->isVisible());
    EXPECT_FALSE(xv->getViewFor(1)->isVisible());
    EXPECT_FALSE(xv->getViewFor(2)->isVisible());
    EXPECT_TRUE(xv->getVisibleRect(size_t{0}).has_value());
    EXPECT_FALSE(xv->getVisibleRect(1).has_value());
    EXPECT_FALSE(xv->getVisibleRect(2).has_value());

    renderCanvasSnapshot();
    EXPECT_EQ(gtk_xournal_get_last_snapshot_stats(canvas()).pages, 1U);

    // Switch to page 1 in Presentation Mode: mapper & visibility shift exclusively to page 1.
    xv->scrollTo(1);
    pump(150);

    EXPECT_EQ(xv->getCurrentPage(), 1U);
    EXPECT_EQ(layout->getPresentedPage(), 1U);
    EXPECT_EQ(layout->getVisiblePages(), (std::vector<size_t>{1}));
    EXPECT_FALSE(xv->getViewFor(0)->isVisible());
    EXPECT_TRUE(xv->getViewFor(1)->isVisible());
    EXPECT_FALSE(xv->getViewFor(2)->isVisible());
    EXPECT_FALSE(xv->getVisibleRect(size_t{0}).has_value());
    EXPECT_TRUE(xv->getVisibleRect(1).has_value());

    renderCanvasSnapshot();
    EXPECT_EQ(gtk_xournal_get_last_snapshot_stats(canvas()).pages, 1U);

    // scrollAbs must remain ignored in Presentation Mode.
    const auto visBefore = layout->getVisibleRect();
    layout->scrollAbs(visBefore.x + 25.0, visBefore.y + 40.0);
    const auto visAfter = layout->getVisibleRect();
    EXPECT_DOUBLE_EQ(visAfter.x, visBefore.x);
    EXPECT_DOUBLE_EQ(visAfter.y, visBefore.y);

    // Exit Presentation Mode: page 1 stays active and visible.
    control->setViewPresentationMode(false);
    pump(150);
    EXPECT_FALSE(layout->isPresentationMode());
    EXPECT_EQ(layout->getPresentedPage(), std::nullopt);
    EXPECT_EQ(xv->getCurrentPage(), 1U);
    EXPECT_TRUE(xv->getViewFor(1)->isVisible());
    EXPECT_TRUE(xv->getVisibleRect(1).has_value());
}

/// The overlay tiles draw the shadow with cairo, static pages with render nodes: a page must look the same
TEST_F(PhaseD2ViewLayoutTest, ShadowLooksTheSameFromRenderNodesAndFromCairo) {
    GskRenderer* cairoRenderer = gsk_cairo_renderer_new();
    ASSERT_TRUE(gsk_renderer_realize_for_display(cairoRenderer, gtk_widget_get_display(canvas()), nullptr));
    // Also the renderer the window really uses (the GPU one where the machine has it)
    GskRenderer* windowRenderer = gtk_native_get_renderer(gtk_widget_get_native(canvas()));
    ASSERT_NE(windowRenderer, nullptr);

    for (const int scale: {1, 2}) {
        for (const auto& [pw, ph]: {std::pair{300, 160}, std::pair{7, 40}}) {
            const int w = (pw + 60) * scale;
            const int h = (ph + 60) * scale;
            xoj::util::CairoSurfaceSPtr direct(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
            cairo_surface_set_device_scale(direct.get(), scale, scale);
            {
                xoj::util::CairoSPtr cr(cairo_create(direct.get()), xoj::util::adopt);
                Shadow::drawShadow(cr.get(), 30, 30, pw, ph, scale);
            }
            cairo_surface_flush(direct.get());

            for (GskRenderer* renderer: {cairoRenderer, windowRenderer}) {
                GtkSnapshot* snapshot = gtk_snapshot_new();
                gtk_snapshot_scale(snapshot, static_cast<float>(scale), static_cast<float>(scale));
                Shadow::drawShadowNodes(snapshot, 30.0, 30.0, pw, ph, scale);
                GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
                ASSERT_NE(node, nullptr);
                const graphene_rect_t viewport =
                        GRAPHENE_RECT_INIT(0.f, 0.f, static_cast<float>(w), static_cast<float>(h));
                GdkTexture* texture = gsk_renderer_render_texture(renderer, node, &viewport);
                ASSERT_NE(texture, nullptr);
                std::vector<uint8_t> nodes(static_cast<size_t>(w) * static_cast<size_t>(h) * 4U);
                gdk_texture_download(texture, nodes.data(), static_cast<size_t>(w) * 4U);
                g_object_unref(texture);
                gsk_render_node_unref(node);

                const uint8_t* data = cairo_image_surface_get_data(direct.get());
                const int stride = cairo_image_surface_get_stride(direct.get());
                int worst = 0;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w * 4; ++x) {
                        const int a = data[y * stride + x];
                        const int b =
                                nodes[static_cast<size_t>(y) * static_cast<size_t>(w) * 4U + static_cast<size_t>(x)];
                        worst = std::max(worst, std::abs(a - b));
                    }
                }
                EXPECT_LE(worst, 1) << pw << "x" << ph << " @" << scale << " " << G_OBJECT_TYPE_NAME(renderer);
            }
        }
    }
    gsk_renderer_unrealize(cairoRenderer);
    g_object_unref(cairoRenderer);
}

}  // namespace
