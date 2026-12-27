#include <memory>  // for make_unique, unique_ptr
#include <string>  // for string, to_string

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/tools/CursorSelectionType.h"
#include "control/tools/EditSelection.h"
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/XojPage.h"
#include "util/Point.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

using P = xoj::util::Point<double>;

class BindingFollowGtk: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.BindingFollowGtk.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        GError* regErr = nullptr;
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, &regErr))
                << (regErr ? regErr->message : "unknown error");
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setSnapGrid(false);
        control->getSettings()->setSnapRotation(false);
        control->getSettings()->setStrokeFilterEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        page = control->getCurrentPage();
        ASSERT_TRUE(page);
        window->show(nullptr);
        while (g_main_context_iteration(nullptr, false)) {}
        control->getZoomControl()->setZoomFitMode(false);
        control->getZoomControl()->setZoom(1.0);
        control->getScheduler()->start();
        pageView = window->getXournal()->getViewFor(0);
        ASSERT_NE(pageView, nullptr);
    }

    void TearDown() override {
        if (control) {
            control->clearSelection();
            control->getScheduler()->stop();
            while (g_main_context_iteration(nullptr, false)) {}
        }
        window.reset();
        while (g_main_context_iteration(nullptr, false)) {}
        control.reset();
        if (app) {
            g_object_unref(app);
            app = nullptr;
        }
    }

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    void setupBoxesAndArrow() {
        Layer* layer = page->getSelectedLayer();
        ShapeStyle boxStyle;
        boxStyle.corners = ShapeCorners::Sharp;
        boxStyle.width = 2.0;

        auto a = Shape::makeClosed(ShapeKind::Rectangle, {{120, 200}, 80, 60, 0.0}, Color(0x000000U), boxStyle);
        a->setId(101);
        boxA = a.get();
        edit([&](const DocumentWrite& write) { layer->addElement(write, std::move(a)); });

        auto b = Shape::makeClosed(ShapeKind::Rectangle, {{360, 200}, 80, 60, 0.0}, Color(0x000000U), boxStyle);
        b->setId(102);
        boxB = b.get();
        edit([&](const DocumentWrite& write) { layer->addElement(write, std::move(b)); });

        ShapeStyle arrowStyle;
        arrowStyle.width = 2.0;
        auto arr = Shape::makeLinear(ShapeKind::Arrow, {P{160, 200}, P{320, 200}}, Color(0x000000U), arrowStyle);
        arr->setId(201);
        arr->setBinding(ShapeEnd::Start, {boxA->getId()});
        arr->setBinding(ShapeEnd::End, {boxB->getId()});
        arrow = arr.get();
        edit([&](const DocumentWrite& write) { layer->addElement(write, std::move(arr)); });

        edit([&] { xoj::shape::rerouteBindings(*layer, xoj::shape::LayerBindingTargets(*layer)); });
    }

    void expectEndMatchesShownB(const EditSelection* selection, const char* ctx) {
        const auto cloned = selection ? selection->copyAsShown(*boxB) : boxB->clone();
        const auto* shapeClone = static_cast<const Shape*>(cloned.get());
        const P wantEnd = xoj::shape::boundPoint(*shapeClone, boxA->getFrame().centre, {-1, 0});
        EXPECT_NEAR(arrow->getPoints()[1].x, wantEnd.x, 0.5) << ctx;
        EXPECT_NEAR(arrow->getPoints()[1].y, wantEnd.y, 0.5) << ctx;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
    XojPageView* pageView = nullptr;
    Shape* boxA = nullptr;
    Shape* boxB = nullptr;
    Shape* arrow = nullptr;
};

}  // namespace

TEST_F(BindingFollowGtk, LiveDuringDrag) {
    setupBoxesAndArrow();
    const double zoom = window->getXournal()->getZoom();

    auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, boxB);
    EditSelection* rawSel = sel.get();
    window->getXournal()->setSelection(sel.release());

    // 1. Move drag (before mouseUp)
    const double cx = rawSel->getXOnView() + rawSel->getWidth() / 2.0;
    const double cy = rawSel->getYOnView() + rawSel->getHeight() / 2.0;
    rawSel->mouseDown(CURSOR_SELECTION_MOVE, cx * zoom, cy * zoom);
    rawSel->mouseMove((cx + 60.0) * zoom, (cy - 40.0) * zoom, false, false);
    expectEndMatchesShownB(rawSel, "during move drag");
    rawSel->mouseUp();

    // 2. Resize drag (before mouseUp)
    const double rx = rawSel->getXOnView() + rawSel->getWidth();
    const double ry = rawSel->getYOnView() + rawSel->getHeight();
    rawSel->mouseDown(CURSOR_SELECTION_BOTTOM_RIGHT, rx * zoom, ry * zoom);
    rawSel->mouseMove((rx + 40.0) * zoom, (ry + 30.0) * zoom, false, false);
    expectEndMatchesShownB(rawSel, "during resize drag");
    rawSel->mouseUp();

    // 3. Rotate drag (before mouseUp)
    const double topX = rawSel->getXOnView() + rawSel->getWidth() / 2.0;
    const double topY = rawSel->getYOnView() - 30.0;
    rawSel->mouseDown(CURSOR_SELECTION_ROTATE, topX * zoom, topY * zoom);
    rawSel->mouseMove((topX + 50.0) * zoom, (topY + 40.0) * zoom, false, false);
    expectEndMatchesShownB(rawSel, "during rotate drag");
    rawSel->mouseUp();

    control->clearSelection();
    expectEndMatchesShownB(nullptr, "after finalize");
}

TEST_F(BindingFollowGtk, CrossPageRestore) {
    setupBoxesAndArrow();
    const auto pressPts = arrow->getPoints();

    // Insert a second page
    auto page2 = std::make_shared<XojPage>(page->getWidth(), page->getHeight());
    control->getPageController().insertPage(page2, 1);
    while (g_main_context_iteration(nullptr, false)) {}
    XojPageView* view2 = window->getXournal()->getViewFor(1);
    ASSERT_NE(view2, nullptr);

    const double zoom = window->getXournal()->getZoom();
    auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, boxB);
    EditSelection* rawSel = sel.get();
    window->getXournal()->setSelection(sel.release());

    const double cx = rawSel->getXOnView() + rawSel->getWidth() / 2.0;
    const double cy = rawSel->getYOnView() + rawSel->getHeight() / 2.0;
    rawSel->mouseDown(CURSOR_SELECTION_MOVE, cx * zoom, cy * zoom);

    // Move slightly on page 1 -> arrow follows
    rawSel->mouseMove((cx + 50.0) * zoom, cy * zoom, false, false);
    EXPECT_NE(arrow->getPoints(), pressPts);

    // Move onto page 2 -> follower restores to press-time points
    const auto diff = view2->getPixelPosition() - pageView->getPixelPosition();
    rawSel->mouseMove(cx * zoom + diff.x, cy * zoom + diff.y, false, false);
    EXPECT_EQ(arrow->getPoints(), pressPts);

    // Move back onto page 1 -> follower re-updates to live transformed position
    rawSel->mouseMove((cx + 75.0) * zoom - diff.x, (cy - 20.0) * zoom - diff.y, false, false);
    ASSERT_EQ(rawSel->getView(), pageView);
    expectEndMatchesShownB(rawSel, "after dragging back onto page 1");

    rawSel->mouseUp();
    control->clearSelection();
}
