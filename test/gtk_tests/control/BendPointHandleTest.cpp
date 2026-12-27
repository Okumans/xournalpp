#include <cmath>    // for hypot
#include <memory>   // for unique_ptr, make_unique
#include <string>   // for string, to_string
#include <utility>  // for move
#include <vector>   // for vector

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/UndoRedoController.h"
#include "control/files/DocumentOpener.h"
#include "control/interaction/ElementInteraction.h"
#include "control/jobs/XournalScheduler.h"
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
#include "model/ShapeGeometry.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Point.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

using P = xoj::util::Point<double>;
using xoj::interaction::ElementHandle;
using xoj::interaction::HandleDragContext;
using xoj::interaction::HandleRole;
using xoj::interaction::interactionFor;

class BendPointHandle: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.BendPointHandleTest.t" + std::to_string(++appCounter);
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
            if (pageView) {
                pageView->endText();
            }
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
        while (g_main_context_iteration(nullptr, false)) {}
    }

    EditSelection* selection() const { return window->getXournal()->getSelection(); }

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    Shape* addLinear(ShapeKind kind, std::vector<P> pts, PathMode pathMode = PathMode::Curved) {
        ShapeStyle style;
        style.pathMode = pathMode;
        auto owned = Shape::makeLinear(kind, std::move(pts), Color(0x000000ffU), style);
        Shape* raw = owned.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });
        return raw;
    }

    Shape* addBox(P centre, double w = 80.0, double h = 60.0) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        style.width = 2.0;
        auto owned = Shape::makeClosed(ShapeKind::Rectangle, {centre, w, h, 0.0}, Color(0x000000ffU), style);
        Shape* raw = owned.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });
        return raw;
    }

    void select(const Element* e) {
        auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, e);
        window->getXournal()->setSelection(sel.release());
        ASSERT_NE(selection(), nullptr);
    }

    void undo() {
        control->clearSelection();
        control->getUndoRedoHandler()->undo();
    }

    void redo() {
        control->clearSelection();
        control->getUndoRedoHandler()->redo();
    }

    Shape* findOnlyShapeOnLayer(ShapeKind kind) const {
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE && static_cast<const Shape*>(e)->getKind() == kind) {
                return const_cast<Shape*>(static_cast<const Shape*>(e));
            }
        }
        return nullptr;
    }

    std::size_t elementCount() const { return page->getSelectedLayer()->getElementsView().size(); }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
    XojPageView* pageView = nullptr;
};

}  // namespace

TEST_F(BendPointHandle, MidpointDragInsertsUndoRedo) {
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{100, 200}, P{300, 200}});
    const P mid{200, 200};
    select(arrow);

    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();
    EXPECT_EQ(sel->getSelectionTypeForPos(mid.x * zoom, mid.y * zoom, zoom), CURSOR_SELECTION_HANDLE);
    sel->mouseDown(CURSOR_SELECTION_HANDLE, mid.x * zoom, mid.y * zoom);
    sel->mouseMove(200.0 * zoom, 140.0 * zoom, false, false);
    sel->mouseUp();

    ASSERT_EQ(arrow->getPoints().size(), 3U);
    EXPECT_NEAR(arrow->getPoints()[1].x, 200.0, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].y, 140.0, 0.5);
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Insert bend point");

    undo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->getPoints().size(), 2U);

    redo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    ASSERT_EQ(arrow->getPoints().size(), 3U);
    EXPECT_NEAR(arrow->getPoints()[1].y, 140.0, 0.5);
}

TEST_F(BendPointHandle, MidpointClickAndCancelRestore) {
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{100, 200}, P{300, 200}});
    const P mid{200, 200};
    select(arrow);

    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();

    // < 1 px click on midpoint inserts nothing and adds no undo
    sel->mouseDown(CURSOR_SELECTION_HANDLE, mid.x * zoom, mid.y * zoom);
    sel->mouseMove((mid.x + 0.4) * zoom, mid.y * zoom, false, false);
    sel->mouseUp();
    EXPECT_EQ(arrow->getPoints().size(), 2U);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());

    // Cancel mid-drag removes tentative bend point
    sel->mouseDown(CURSOR_SELECTION_HANDLE, mid.x * zoom, mid.y * zoom);
    sel->mouseMove(200.0 * zoom, 120.0 * zoom, false, false);
    EXPECT_EQ(static_cast<const Shape*>(sel->getShownElement())->getPoints().size(), 3U);
    EXPECT_EQ(arrow->getPoints().size(), 2U) << "the arrow on the layer changes at the release";
    EXPECT_TRUE(sel->cancelDrag());
    EXPECT_EQ(arrow->getPoints().size(), 2U);
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(BendPointHandle, MidpointActiveHandleReportsInsertedBendPoint) {
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{100, 200}, P{300, 200}});
    const auto handles = interactionFor(*arrow).handles(*arrow);
    auto midIt = std::find_if(handles.begin(), handles.end(),
                              [](const ElementHandle& h) { return h.role == HandleRole::Midpoint; });
    ASSERT_NE(midIt, handles.end());

    HandleDragContext ctx{*control, *pageView, page, *page->getSelectedLayer(), 1.0};
    auto drag = interactionFor(*arrow).beginHandleDrag(*arrow, *midIt, ctx);
    ASSERT_NE(drag, nullptr);
    EXPECT_FALSE(drag->activeHandle().has_value());

    drag->move(200.0, 140.0, {});
    const auto active = drag->activeHandle();
    ASSERT_TRUE(active.has_value());
    EXPECT_EQ(active->role, HandleRole::Point);
    EXPECT_EQ(active->index, 1U);
    EXPECT_NEAR(active->pos.x, 200.0, 0.5);
    EXPECT_NEAR(active->pos.y, 140.0, 0.5);

    drag->cancel();
    EXPECT_EQ(arrow->getPoints().size(), 2U);
}

TEST_F(BendPointHandle, BendPointDragMovesAndReaimsBoundEnds) {
    Shape* boxA = addBox({100, 200});
    Shape* boxB = addBox({400, 200});
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{140, 200}, P{250, 200}, P{360, 200}});
    edit([&] { arrow->setBinding(ShapeEnd::Start, {boxA->getId()}); });
    edit([&] { arrow->setBinding(ShapeEnd::End, {boxB->getId()}); });
    xoj::shape::rerouteBindings(*page->getSelectedLayer(), xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));

    const P oldStart = arrow->getPoints()[0];
    const P oldEnd = arrow->getPoints()[2];

    select(arrow);
    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();
    sel->mouseDown(CURSOR_SELECTION_HANDLE, 250.0 * zoom, 200.0 * zoom);
    sel->mouseMove(250.0 * zoom, 80.0 * zoom, false, false);
    sel->mouseUp();

    EXPECT_NEAR(arrow->getPoints()[1].x, 250.0, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].y, 80.0, 0.5);
    EXPECT_LT(arrow->getPoints()[0].y, oldStart.y - 5.0);
    EXPECT_LT(arrow->getPoints()[2].y, oldEnd.y - 5.0);
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Move bend point");

    undo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    EXPECT_NEAR(arrow->getPoints()[1].y, 200.0, 0.5);
    EXPECT_NEAR(arrow->getPoints()[0].y, oldStart.y, 0.5);

    redo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    EXPECT_NEAR(arrow->getPoints()[1].y, 80.0, 0.5);
}

TEST_F(BendPointHandle, TinySegmentHidesMidpointHandle) {
    // Segment length = 20 px (< 28 px at zoom 1.0)
    Shape* line = addLinear(ShapeKind::Line, {P{100, 100}, P{120, 100}});
    select(line);
    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();

    // At the exact midpoint (110, 100), both endpoints are 10 px away (> HANDLE_HIT_RADIUS? wait: check pick type!)
    // Use a 26 px segment so midpoint is 13 px away from both endpoints (> 12 px hit radius if hit radius is 12)
    control->clearSelection();
    Shape* line26 = addLinear(ShapeKind::Line, {P{100, 200}, P{126, 200}});
    select(line26);
    sel = selection();
    EXPECT_NE(sel->getSelectionTypeForPos(113.0 * zoom, 200.0 * zoom, zoom), CURSOR_SELECTION_HANDLE);

    // At zoom 2.0, the 26 px segment becomes 52 screen pixels (>= 28 px): midpoint is now visible!
    control->getZoomControl()->setZoom(2.0);
    EXPECT_EQ(sel->getSelectionTypeForPos(113.0 * 2.0, 200.0 * 2.0, 2.0), CURSOR_SELECTION_HANDLE);
}

TEST_F(BendPointHandle, RemoveBendPointDoubleClickAndDelete) {
    Shape* boxA = addBox({100, 200});
    Shape* boxB = addBox({400, 200});
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{140, 200}, P{250, 100}, P{360, 200}});
    edit([&] { arrow->setBinding(ShapeEnd::Start, {boxA->getId()}); });
    edit([&] { arrow->setBinding(ShapeEnd::End, {boxB->getId()}); });
    xoj::shape::rerouteBindings(*page->getSelectedLayer(), xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));

    select(arrow);
    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();

    // Double-clicking an endpoint must NOT remove it (returns false so label editing proceeds)
    const P endPt = arrow->getPoints()[2];
    EXPECT_FALSE(sel->removeHandleAt(endPt.x * zoom, endPt.y * zoom));
    EXPECT_EQ(arrow->getPoints().size(), 3U);

    // Double-clicking the bend point (simulating 2nd press starting a BendPointDrag first) removes only the bend point
    sel->mouseDown(CURSOR_SELECTION_HANDLE, 250.0 * zoom, 100.0 * zoom);
    EXPECT_TRUE(sel->removeHandleAt(250.0 * zoom, 100.0 * zoom));
    EXPECT_EQ(arrow->getPoints().size(), 2U);
    EXPECT_NEAR(arrow->getPoints()[0].y, 200.0, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].y, 200.0, 0.5);
    EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Remove bend point");

    // Undo restores the bend point and bent end positions
    undo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    ASSERT_EQ(arrow->getPoints().size(), 3U);
    EXPECT_NEAR(arrow->getPoints()[1].y, 100.0, 0.5);

    // Delete key while hovering bend point removes only the bend point
    select(arrow);
    sel = selection();
    EXPECT_EQ(sel->getSelectionTypeForPos(250.0 * zoom, 100.0 * zoom, zoom), CURSOR_SELECTION_HANDLE);
    window->getXournal()->deleteSelection(sel);
    ASSERT_NE(selection(), nullptr);
    EXPECT_EQ(arrow->getPoints().size(), 2U);

    // Delete key while NOT hovering a bend point (on the line body away from the midpoint) deletes the whole shape
    EXPECT_EQ(selection()->getSelectionTypeForPos(180.0 * zoom, 200.0 * zoom, zoom), CURSOR_SELECTION_MOVE);
    window->getXournal()->deleteSelection(selection());
    EXPECT_EQ(selection(), nullptr);
    EXPECT_EQ(findOnlyShapeOnLayer(ShapeKind::Arrow), nullptr);
}

TEST_F(BendPointHandle, SelfBindingThreePointArrowAndCollapseGuard) {
    Shape* box = addBox({200, 200});
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{240, 200}, P{320, 120}, P{260, 120}});
    edit([&] { arrow->setBinding(ShapeEnd::Start, {box->getId()}); });
    xoj::shape::rerouteBindings(*page->getSelectedLayer(), xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));

    // Drag the free End onto the same box -> self-binding succeeds on 3-point arrow
    select(arrow);
    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();
    const P endPt = arrow->getPoints()[2];
    sel->mouseDown(CURSOR_SELECTION_HANDLE, endPt.x * zoom, endPt.y * zoom);
    sel->mouseMove(200.0 * zoom, 175.0 * zoom, false, false);
    sel->mouseUp();

    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, box->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());

    // Remove the only bend point -> collapses to 2 points and clears End binding safely
    const P bend = arrow->getPoints()[1];
    EXPECT_TRUE(sel->removeHandleAt(bend.x * zoom, bend.y * zoom));
    EXPECT_EQ(arrow->getPoints().size(), 2U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, box->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);

    // Undo restores both the bend point and the self-binding
    undo();
    arrow = findOnlyShapeOnLayer(ShapeKind::Arrow);
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->getPoints().size(), 3U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::Start).target, box->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
}

TEST_F(BendPointHandle, BindingFollowPreservesBendPointsOnCurvedArrow) {
    Shape* boxA = addBox({100, 200});
    Shape* boxB = addBox({400, 200});
    const P bend{250, 90};
    Shape* arrow = addLinear(ShapeKind::Arrow, {P{140, 200}, bend, P{360, 200}}, PathMode::Curved);
    edit([&] { arrow->setBinding(ShapeEnd::Start, {boxA->getId()}); });
    edit([&] { arrow->setBinding(ShapeEnd::End, {boxB->getId()}); });
    xoj::shape::rerouteBindings(*page->getSelectedLayer(), xoj::shape::LayerBindingTargets(*page->getSelectedLayer()));

    const P oldStart = arrow->getPoints()[0];
    const P oldEnd = arrow->getPoints()[2];

    // Move boxB
    select(boxB);
    EditSelection* sel = selection();
    const double zoom = window->getXournal()->getZoom();
    const double cx = sel->getXOnView() + sel->getWidth() / 2.0;
    const double cy = sel->getYOnView() + sel->getHeight() / 2.0;
    sel->mouseDown(CURSOR_SELECTION_MOVE, cx * zoom, cy * zoom);
    sel->mouseMove((cx + 60.0) * zoom, (cy + 80.0) * zoom, false, false);

    // Bend point and Start end are untouched; End follows boxB aimed from the bend point
    ASSERT_EQ(arrow->getPoints().size(), 3U);
    EXPECT_NEAR(arrow->getPoints()[0].x, oldStart.x, 0.5);
    EXPECT_NEAR(arrow->getPoints()[0].y, oldStart.y, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].x, bend.x, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].y, bend.y, 0.5);
    EXPECT_GT(std::hypot(arrow->getPoints()[2].x - oldEnd.x, arrow->getPoints()[2].y - oldEnd.y), 20.0);

    sel->mouseUp();
    EXPECT_NEAR(arrow->getPoints()[1].x, bend.x, 0.5);
    EXPECT_NEAR(arrow->getPoints()[1].y, bend.y, 0.5);
}
