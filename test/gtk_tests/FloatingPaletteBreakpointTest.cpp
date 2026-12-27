/*
 * Xournal++
 *
 * GTK tests verifying that the floating side color palette hides on narrow windows (<= 600sp)
 * and remains hidden for layouts without toolbarLeft1 items (e.g. Minimal).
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
#include "control/files/DocumentOpener.h"
#include "control/settings/Settings.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "gui/GladeSearchpath.h"
#include "gui/Layout.h"
#include "gui/MainWindow.h"
#include "gui/toolbarMenubar/model/ToolbarData.h"

#include "WaitFor.h"

namespace {

void pump(int ms = 120) {
    const gint64 end = g_get_monotonic_time() + static_cast<gint64>(ms) * 1000;
    do {
        while (g_main_context_iteration(nullptr, false)) {}
        if (ms > 0) {
            g_usleep(5000);
        }
    } while (g_get_monotonic_time() < end);
}

class FloatingPaletteBreakpointTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.FloatingPaletteBreakpointTest.t" + std::to_string(++appCounter);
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
        window->show(nullptr);
        pump(150);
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

    void emitBreakpoint(const char* signalName) {
        auto* bp = ADW_BREAKPOINT(gtk_builder_get_object(window->getBuilder(), "compactPaletteBreakpoint"));
        ASSERT_NE(bp, nullptr);
        g_signal_emit_by_name(bp, signalName);
        pump(100);
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

}  // namespace

TEST_F(FloatingPaletteBreakpointTest, HidesOnCompactBreakpointAndRestoresWhenWidened) {
    GtkWidget* palette = window->get("floatingPalette");
    GtkWidget* tbLeft1 = window->get("tbLeft1");
    ASSERT_NE(palette, nullptr);
    ASSERT_NE(tbLeft1, nullptr);

    // Ensure a layout with left-bar items is active (Keyboard has toolbarLeft1 colors).
    window->toolbarSelected("Keyboard");
    pump(150);
    ASSERT_TRUE(gtk_widget_get_visible(tbLeft1));

    // Wide state: palette visible, leftInset > 0.
    emitBreakpoint("unapply");
    EXPECT_TRUE(gtk_widget_get_visible(palette));
    EXPECT_GT(window->getLayout()->getLeftInset(), 0);

    // Narrow state (<= 600sp): palette hidden, leftInset == 0.
    emitBreakpoint("apply");
    EXPECT_FALSE(gtk_widget_get_visible(palette));
    EXPECT_EQ(window->getLayout()->getLeftInset(), 0);

    // Widening back restores palette and leftInset.
    emitBreakpoint("unapply");
    EXPECT_TRUE(gtk_widget_get_visible(palette));
    EXPECT_GT(window->getLayout()->getLeftInset(), 0);
}

TEST_F(FloatingPaletteBreakpointTest, EmptyLeftToolbarKeepsPaletteHiddenAtAllWidths) {
    GtkWidget* palette = window->get("floatingPalette");
    GtkWidget* tbLeft1 = window->get("tbLeft1");
    ASSERT_NE(palette, nullptr);
    ASSERT_NE(tbLeft1, nullptr);

    GKeyFile* kf = g_key_file_new();
    g_key_file_set_list_separator(kf, ',');
    static constexpr const char* kEmptyLeftIni = "[EmptyLeft]\n"
                                                 "name=EmptyLeft\n"
                                                 "toolbarTop1=PEN,HIGHLIGHTER,ERASER\n"
                                                 "toolbarLeft1=\n";
    g_key_file_load_from_data(kf, kEmptyLeftIni, -1, G_KEY_FILE_NONE, nullptr);
    auto emptyLeft = std::make_unique<ToolbarData>(false);
    emptyLeft->setId("EmptyLeft");
    emptyLeft->load(kf, "EmptyLeft", control->getPalette());
    g_key_file_unref(kf);

    window->toolbarSelected(emptyLeft.get());
    pump(150);
    ASSERT_FALSE(gtk_widget_get_visible(tbLeft1));

    emitBreakpoint("unapply");
    EXPECT_FALSE(gtk_widget_get_visible(palette));
    EXPECT_EQ(window->getLayout()->getLeftInset(), 0);

    emitBreakpoint("apply");
    EXPECT_FALSE(gtk_widget_get_visible(palette));
    EXPECT_EQ(window->getLayout()->getLeftInset(), 0);
}

TEST_F(FloatingPaletteBreakpointTest, VerticalPositionStaysFixedWhenStyleBarToggles) {
    GtkWidget* palette = window->get("floatingPalette");
    GtkWidget* winWidget = GTK_WIDGET(window->getWindow());
    ASSERT_NE(palette, nullptr);
    ASSERT_NE(winWidget, nullptr);

    window->toolbarSelected("Keyboard");
    emitBreakpoint("unapply");
    control->getToolController().selectTool(TOOL_PEN);
    ASSERT_TRUE(xoj::test::waitFor([palette] { return gtk_widget_get_visible(palette); }));
    pump(200);  // for the layout: what follows expects that the palette does not move any more

    const graphene_point_t origin = GRAPHENE_POINT_INIT(0, 0);
    graphene_point_t ptPen{};
    ASSERT_TRUE(gtk_widget_compute_point(palette, winWidget, &origin, &ptPen));

    control->getToolController().selectTool(TOOL_LASER_POINTER_PEN);
    pump(200);
    graphene_point_t ptLaser{};
    ASSERT_TRUE(gtk_widget_compute_point(palette, winWidget, &origin, &ptLaser));

    EXPECT_NEAR(ptPen.y, ptLaser.y, 1.0f);

    control->getToolController().selectTool(TOOL_PEN);
    pump(200);
    graphene_point_t ptPenAgain{};
    ASSERT_TRUE(gtk_widget_compute_point(palette, winWidget, &origin, &ptPenAgain));

    EXPECT_NEAR(ptPen.y, ptPenAgain.y, 1.0f);
}
