#include <algorithm>  // for sort
#include <cmath>      // for atan2, hypot, round
#include <memory>     // for unique_ptr, make_unique
#include <numbers>    // for pi
#include <string>     // for string, to_string
#include <utility>    // for move
#include <vector>     // for vector

#include <adwaita.h>
#include <config-test.h>
#include <gdk/gdkkeysyms.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ClipboardController.h"
#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/ToolHandler.h"
#include "control/UndoRedoController.h"
#include "control/actions/ActionDatabase.h"
#include "control/files/DocumentOpener.h"
#include "control/interaction/ElementInteraction.h"
#include "control/jobs/XournalScheduler.h"
#include "control/layer/LayerController.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "control/tools/CursorSelectionType.h"
#include "control/tools/EditSelection.h"
#include "control/toolstyle/ToolController.h"  // for ToolController
#include "control/zoom/ZoomControl.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/InputEvents.h"
#include "gui/inputdevices/MouseInputHandler.h"
#include "gui/widgets/XournalWidget.h"
#include "model/Document.h"
#include "model/ElementInsertionPosition.h"
#include "model/Layer.h"
#include "model/Shape.h"
#include "model/ShapeBinding.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
#include "util/Point.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentEdit.h"
#include "config.h"  // for PROJECT_STRING
#include "filesystem.h"

namespace {

using P = xoj::util::Point<double>;
using xoj::interaction::DragModifiers;
using xoj::interaction::SelectionLook;


/// A mouse whose presses and motions are driven by the test, through the real input handler
class InjectedMouse: public MouseInputHandler {
public:
    using MouseInputHandler::MouseInputHandler;
    void press(InputEvent event) {
        deviceClassPressed = true;
        actionStart(event);
    }
    void move(InputEvent event) { actionMotion(event); }
    void release(InputEvent event) {
        deviceClassPressed = false;
        actionEnd(event);
    }
};

class EndpointHandle: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.EndpointHandleTest.t" + std::to_string(++appCounter);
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
        auto* display = gtk_widget_get_display(window->getXournal()->getWidget());
        device = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(display)));
    }

    void TearDown() override {
        if (control) {
            if (pageView) {
                // Not through pageView: a test may have deleted its page, and the view with it
                window->getXournal()->endTextAllPages();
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
    /// The selected line as it is shown: the drag of an end changes the line itself only at the release
    const Shape* shown() const { return static_cast<const Shape*>(selection()->getShownElement()); }

    /// Changes a shown document with it locked
    template <class Change>
    void edit(Change&& change) {
        xoj::test::editDocument(*control, change);
    }

    Shape* addLine(ShapeKind kind, P a, P b) {
        auto owned = Shape::makeLinear(kind, {a, b}, Color(0x000000ffU), ShapeStyle{});
        Shape* raw = owned.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });
        return raw;
    }

    Shape* addRectangle() {
        auto owned = Shape::makeClosed(ShapeKind::Rectangle, {{400, 300}, 80, 60, 0}, Color(0x000000ffU), ShapeStyle{});
        Shape* raw = owned.get();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(owned)); });
        return raw;
    }

    void select(const Element* e) {
        auto sel = SelectionFactory::createFromElementOnActiveLayer(control.get(), page, pageView, e);
        window->getXournal()->setSelection(sel.release());
        ASSERT_NE(selection(), nullptr);
    }

    /// An arrow bound by its end to a rectangle, both on the active layer
    std::pair<Shape*, Shape*> addBoundArrow() {
        Shape* box = addRectangle();
        Shape* arrow = addLine(ShapeKind::Arrow, {100, 300}, {360, 300});
        edit([&] { arrow->setBinding(ShapeEnd::End, {box->getId()}); });
        return {arrow, box};
    }

    /// Selects `elements` of the active layer together
    void selectAll(std::vector<const Element*> elements) {
        InsertionOrderRef refs;
        for (const Element* e: elements) {
            refs.emplace_back(e, page->getSelectedLayer()->indexOf(e));
        }
        std::sort(refs.begin(), refs.end());
        auto sel = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, pageView, std::move(refs));
        window->getXournal()->setSelection(sel.release());
        ASSERT_NE(selection(), nullptr);
    }

    static std::vector<Shape*> shapesOf(const Layer* layer) {
        std::vector<Shape*> out;
        for (const Element* e: layer->getElementsView()) {
            if (e->getType() == ELEMENT_SHAPE) {
                out.push_back(const_cast<Shape*>(static_cast<const Shape*>(e)));
            }
        }
        return out;
    }

    /// The arrow and the rectangle of a layer that holds both, in the order they were added
    static std::pair<Shape*, Shape*> arrowAndBox(const Layer* layer, size_t first = 0) {
        const auto shapes = shapesOf(layer);
        return {shapes.at(first + 1), shapes.at(first)};
    }

    /// Serializes `selection()` as the clipboard does, and pastes it
    void copyAndPaste() {
        ObjectOutputStream out(new BinObjectEncoding());
        out.writeString(PROJECT_STRING);
        selection()->serialize(out);
        GString* raw = out.stealData();
        std::string bytes(raw->str, raw->len);
        g_string_free(raw, TRUE);
        control->clearSelection();
        ObjectInputStream in;
        ASSERT_TRUE(in.read(bytes.data(), bytes.size()));
        control->getClipboardController().clipboardPasteXournal(in);
    }

    CursorSelectionType typeAt(double x, double y) {
        return selection()->getSelectionTypeForPos(x, y, window->getXournal()->getZoom());
    }

    /// A press on the dot at `from`, a motion to `to` (in as many steps as given), not yet released
    void pressAndDrag(P from, P to, bool shift = false) {
        ASSERT_EQ(typeAt(from.x, from.y), CURSOR_SELECTION_HANDLE);
        selection()->mouseDown(CURSOR_SELECTION_HANDLE, from.x, from.y);
        selection()->mouseMove((from.x + to.x) / 2, (from.y + to.y) / 2, false, shift);
        selection()->mouseMove(to.x, to.y, false, shift);
    }

    void drag(P from, P to) {
        pressAndDrag(from, to);
        selection()->mouseUp();
    }

    static void expectPoint(const P& actual, const P& expected, const char* what) {
        EXPECT_NEAR(actual.x, expected.x, 1e-6) << what;
        EXPECT_NEAR(actual.y, expected.y, 1e-6) << what;
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    PageRef page;
    XojPageView* pageView = nullptr;
    DeviceId device;
};

}  // namespace

TEST_F(EndpointHandle, SingleLineShowsTwoDotsNoFrame) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);

    EXPECT_EQ(selection()->getSelectionLook(), SelectionLook::Handles);
    EXPECT_EQ(typeAt(100, 100), CURSOR_SELECTION_HANDLE);
    EXPECT_EQ(typeAt(300, 200), CURSOR_SELECTION_HANDLE);
    EXPECT_EQ(typeAt(104, 103), CURSOR_SELECTION_HANDLE) << "the dot has a generous radius";
    EXPECT_EQ(typeAt(150, 125), CURSOR_SELECTION_MOVE) << "the body moves it";
    EXPECT_EQ(typeAt(200, 150), CURSOR_SELECTION_HANDLE) << "the midpoint inserts a bend point";
    // Inside the bounding box but away from the line: the press goes to the page
    EXPECT_EQ(typeAt(120, 190), CURSOR_SELECTION_NONE);
    EXPECT_EQ(typeAt(280, 110), CURSOR_SELECTION_NONE);
    // None of the box's resize or rotate handles: the corner of the box is not a handle
    EXPECT_EQ(typeAt(300, 100), CURSOR_SELECTION_NONE);
    EXPECT_EQ(typeAt(200, 100 - 30), CURSOR_SELECTION_NONE) << "no rotate handle above the box";

    // The press on a dot is the dot's, with the interaction's handle recorded
    selection()->mouseDown(CURSOR_SELECTION_HANDLE, 300, 200);
    ASSERT_TRUE(selection()->getPressedHandle().has_value());
    EXPECT_EQ(selection()->getPressedHandle()->index, 1U);
    EXPECT_TRUE(selection()->hasHandleDrag());
    selection()->mouseUp();
    EXPECT_FALSE(selection()->hasHandleDrag());
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo()) << "a click on a dot is not a drag";
}

TEST_F(EndpointHandle, ArrowsToo) {
    control->getToolController().selectTool(TOOL_SELECT_OBJECT);
    Shape* arrow = addLine(ShapeKind::Arrow, {100, 100}, {300, 100});
    select(arrow);
    EXPECT_EQ(selection()->getSelectionLook(), SelectionLook::Handles);
    EXPECT_EQ(typeAt(300, 100), CURSOR_SELECTION_HANDLE);
}

TEST_F(EndpointHandle, MultiSelectionKeepsFrame) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    Shape* rect = addRectangle();
    InsertionOrderRef refs;
    refs.emplace_back(line, 0);
    refs.emplace_back(rect, 1);
    auto sel = SelectionFactory::createFromElementsOnActiveLayer(control.get(), page, pageView, std::move(refs));
    window->getXournal()->setSelection(sel.release());
    ASSERT_NE(selection(), nullptr);
    EXPECT_EQ(selection()->getSelectionLook(), SelectionLook::Frame);
    // The corner of the box is a resize handle again
    const auto box = selection()->getRect();
    EXPECT_NE(typeAt(box.x + box.width, box.y + box.height), CURSOR_SELECTION_NONE);
}

TEST_F(EndpointHandle, DragMovesOnlyThatEndAndUndoRedo) {
    for (const ShapeKind kind: {ShapeKind::Line, ShapeKind::Arrow}) {
        SCOPED_TRACE(static_cast<int>(kind));
        control->getToolController().selectTool(TOOL_SMART_SELECT);
        Shape* line = addLine(kind, {100, 100}, {300, 200});
        select(line);

        drag({300, 200}, {350, 260});
        expectPoint(line->getPoints()[0], {100, 100}, "the start stays");
        expectPoint(line->getPoints()[1], {350, 260}, "the end is under the pointer");
        ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
        EXPECT_EQ(control->getUndoRedoHandler()->undoDescription(), "Undo: Move end point");

        // The dots follow the ends
        ASSERT_NE(selection(), nullptr);
        EXPECT_EQ(typeAt(350, 260), CURSOR_SELECTION_HANDLE);
        EXPECT_EQ(typeAt(100, 100), CURSOR_SELECTION_HANDLE);

        UndoRedoController::undo(control.get());
        expectPoint(line->getPoints()[0], {100, 100}, "undo: start");
        expectPoint(line->getPoints()[1], {300, 200}, "undo: end");
        EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
        UndoRedoController::redo(control.get());
        expectPoint(line->getPoints()[0], {100, 100}, "redo: start");
        expectPoint(line->getPoints()[1], {350, 260}, "redo: end");

        // The start end too, past the other one
        ASSERT_NE(selection(), nullptr);
        drag({100, 100}, {40, 330});
        expectPoint(line->getPoints()[0], {40, 330}, "start dragged");
        expectPoint(line->getPoints()[1], {350, 260}, "end stays");

        window->getXournal()->clearSelection();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        control->getUndoRedoHandler()->clearContents();
    }
}

TEST_F(EndpointHandle, DragAfterUnfinalisedMove) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);

    // Move the whole line by (50, 30) with the body (away from the midpoint handle), as a press and drag; no finalise
    ASSERT_EQ(typeAt(150, 125), CURSOR_SELECTION_MOVE);
    selection()->mouseDown(CURSOR_SELECTION_MOVE, 150, 125);
    selection()->mouseMove(175, 140, false, false);
    selection()->mouseMove(200, 155, false, false);
    selection()->mouseUp();

    // The dots are on the moved line
    EXPECT_EQ(typeAt(350, 230), CURSOR_SELECTION_HANDLE);
    EXPECT_EQ(typeAt(150, 130), CURSOR_SELECTION_HANDLE);
    EXPECT_EQ(typeAt(100, 100), CURSOR_SELECTION_NONE) << "the old place is not the line's any more";

    drag({350, 230}, {420, 300});
    expectPoint(line->getPoints()[0], {150, 130}, "the other end is where the move put it");
    expectPoint(line->getPoints()[1], {420, 300}, "the end is under the pointer");

    // Two undo steps: the end, then the move
    UndoRedoController::undo(control.get());
    expectPoint(line->getPoints()[0], {150, 130}, "undo 1: start");
    expectPoint(line->getPoints()[1], {350, 230}, "undo 1: end");
    UndoRedoController::undo(control.get());
    expectPoint(line->getPoints()[0], {100, 100}, "undo 2: start");
    expectPoint(line->getPoints()[1], {300, 200}, "undo 2: end");
}

TEST_F(EndpointHandle, DragAfterKeyboardScale) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 100});
    select(line);
    ASSERT_TRUE(selection()->scaleSelection(1.5));
    const auto end = line->getPoints()[1];
    EXPECT_GT(end.x, 300 + 1) << "the keyboard scale still works on a single line";
    EXPECT_EQ(typeAt(end.x, end.y), CURSOR_SELECTION_HANDLE) << "and the dots follow it";
    EXPECT_EQ(typeAt(line->getPoints()[0].x, line->getPoints()[0].y), CURSOR_SELECTION_HANDLE);
}

TEST_F(EndpointHandle, ShiftSnapsToFifteenDegreesAtPressAndAtRelease) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 100});
    select(line);

    // With Shift held during the motion: the end is on a multiple of 15 degrees about the start
    pressAndDrag({300, 100}, {270, 190}, /*shift=*/true);
    {
        const auto& e = shown()->getPoints()[1];
        const double angle = std::atan2(e.y - 100, e.x - 100);
        const double step = angle / (std::numbers::pi / 12);
        EXPECT_NEAR(step, std::round(step), 1e-9);
        EXPECT_NEAR(std::hypot(e.x - 100, e.y - 100), std::hypot(170, 90), 1e-6) << "the length is the pointer's";
    }
    selection()->mouseUp({.shift = true});
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
    UndoRedoController::undo(control.get());

    // Shift pressed only at the release (no motion after): the release snaps
    pressAndDrag({300, 100}, {270, 190});
    {
        const auto& e = shown()->getPoints()[1];
        expectPoint(e, {270, 190}, "free while Shift is up");
    }
    selection()->mouseUp({.shift = true});
    {
        const auto& e = line->getPoints()[1];
        const double step = std::atan2(e.y - 100, e.x - 100) / (std::numbers::pi / 12);
        EXPECT_NEAR(step, std::round(step), 1e-9) << "the release modifiers are applied";
    }
    UndoRedoController::undo(control.get());
    // Shift held during the motion and let go before the release: free
    pressAndDrag({300, 100}, {270, 190}, /*shift=*/true);
    selection()->mouseUp({});
    expectPoint(line->getPoints()[1], {270, 190}, "free: the release has no Shift");
}

TEST_F(EndpointHandle, LessThanAPixelAddsNoUndo) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);
    drag({300, 200}, {300.4, 200.3});
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    expectPoint(line->getPoints()[1], {300, 200}, "back where it was");
    // Moved away and back to the start: also nothing
    drag({300, 200}, {330, 260});
    UndoRedoController::undo(control.get());
    drag({300, 200}, {300, 200});
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(EndpointHandle, PressMissingTheDotFallsBackToTheHoveredOne) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);
    ASSERT_EQ(typeAt(300, 200), CURSOR_SELECTION_HANDLE);  // hovered
    // The press itself is reported a little off the dot (outside its radius): the hovered dot is still dragged
    selection()->mouseDown(CURSOR_SELECTION_HANDLE, 330, 240);
    EXPECT_TRUE(selection()->hasHandleDrag());
    selection()->mouseMove(310, 210, false, false);
    expectPoint(shown()->getPoints()[1], {310, 210}, "dragged");
    selection()->mouseUp();

    // Nothing hovered and nothing under the press: no drag, no crash
    ASSERT_EQ(typeAt(200, 100 - 80), CURSOR_SELECTION_NONE);
    selection()->mouseDown(CURSOR_SELECTION_HANDLE, 600, 600);
    EXPECT_FALSE(selection()->hasHandleDrag());
    EXPECT_FALSE(selection()->getPressedHandle().has_value());
    EXPECT_FALSE(selection()->isMoving());
    selection()->mouseMove(620, 620, false, false);
    selection()->mouseUp();
    expectPoint(line->getPoints()[1], {310, 210}, "untouched");
}

TEST_F(EndpointHandle, EscapeCancelsTheDrag) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);
    pressAndDrag({300, 200}, {380, 280});
    expectPoint(shown()->getPoints()[1], {380, 280}, "live");
    expectPoint(line->getPoints()[1], {300, 200}, "the line on the layer changes at the release");
    ASSERT_TRUE(window->getXournal()->onKeyPressEvent(KeyEvent{GDK_KEY_Escape, GdkModifierType(0), nullptr}));
    expectPoint(line->getPoints()[1], {300, 200}, "put back");
    EXPECT_FALSE(selection()->hasHandleDrag());
    ASSERT_NE(selection(), nullptr) << "the first Escape ends the drag only";
    selection()->mouseUp();  // the release that comes later
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    expectPoint(line->getPoints()[1], {300, 200}, "still there");
}

/// The drag never outlives its gesture: every way of letting go of the selection mid-drag puts the end back
TEST_F(EndpointHandle, EveryExitMidDragPutsTheEndBack) {
    enum class Exit { Clear, Delete, Undo, ToolChange, Destroy };
    for (const Exit how: {Exit::Clear, Exit::Delete, Exit::Undo, Exit::ToolChange, Exit::Destroy}) {
        SCOPED_TRACE(static_cast<int>(how));
        control->getToolController().selectTool(TOOL_SMART_SELECT);
        Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
        select(line);
        if (how == Exit::Undo) {
            // Something to undo, so that the undo does something
            drag({100, 100}, {80, 90});
        }
        const P start = line->getPoints()[0];
        const P end = line->getPoints()[1];
        pressAndDrag(end, {380, 280});
        expectPoint(shown()->getPoints()[1], {380, 280}, "live");
        const bool undoable = control->getUndoRedoHandler()->canUndo();

        switch (how) {
            case Exit::Clear:
                window->getXournal()->clearSelection();
                break;
            case Exit::Destroy:
                control->clearSelection();
                break;
            case Exit::Delete:
                window->getXournal()->deleteSelection();
                break;
            case Exit::Undo:
                UndoRedoController::undo(control.get());
                break;
            case Exit::ToolChange:
                control->getToolController().selectTool(TOOL_SELECT_RECT);
                break;
        }
        if (how == Exit::Undo) {
            // The drag was cancelled first, then the earlier step undone
            expectPoint(line->getPoints()[0], {100, 100}, "undone");
            expectPoint(line->getPoints()[1], end, "the end is not left at the pointer");
        } else {
            expectPoint(line->getPoints()[0], start, "start");
            expectPoint(line->getPoints()[1], end, "end put back");
        }
        if (how != Exit::Delete && how != Exit::Undo) {
            EXPECT_EQ(control->getUndoRedoHandler()->canUndo(), undoable) << "no undo step for a cancelled drag";
        }
        if (selection()) {
            EXPECT_FALSE(selection()->hasHandleDrag());
            window->getXournal()->clearSelection();
        }
        if (how == Exit::Delete) {
            UndoRedoController::undo(control.get());  // the deletion is of the line as it was before the drag
            expectPoint(line->getPoints()[1], end, "deleted as it was");
            window->getXournal()->clearSelection();
        }
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        control->getUndoRedoHandler()->clearContents();
        // A fresh gesture works after any of them
        EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 0U);
    }
}

TEST_F(EndpointHandle, TheDotsPressRadiusIsScreenPixelsAtAnyZoom) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    for (const double zoom: {0.5, 2.0}) {
        SCOPED_TRACE(zoom);
        window->getXournal()->clearSelection();
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        control->getZoomControl()->setZoom(zoom);
        while (g_main_context_iteration(nullptr, false)) {}
        ASSERT_NEAR(window->getXournal()->getZoom(), zoom, 1e-9);
        Shape* line = addLine(ShapeKind::Line, {100, 300}, {300, 200});
        select(line);
        // The end (300, 200) is at (300, 200) * zoom in view pixels; the radius is 12 px whatever the zoom
        const double ex = 300 * zoom;
        const double ey = 200 * zoom;
        EXPECT_EQ(typeAt(ex + 11, ey - 1), CURSOR_SELECTION_HANDLE) << "11 px away is on the dot";
        EXPECT_EQ(typeAt(ex - 1, ey - 11), CURSOR_SELECTION_HANDLE);
        EXPECT_NE(typeAt(ex + 13, ey), CURSOR_SELECTION_HANDLE) << "13 px away is off it";
        EXPECT_NE(typeAt(ex + 9, ey + 9), CURSOR_SELECTION_HANDLE) << "12.7 px away diagonally is off it";
        // And the press there starts the drag
        selection()->mouseDown(CURSOR_SELECTION_HANDLE, ex + 11, ey - 1);
        EXPECT_TRUE(selection()->hasHandleDrag());
        selection()->mouseUp();
    }
}

TEST_F(EndpointHandle, ModifierKeysApplyAtOnceMidDrag) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 100});
    select(line);
    pressAndDrag({300, 100}, {270, 190});
    expectPoint(shown()->getPoints()[1], {270, 190}, "free");

    // Shift pressed with the pointer still: the end snaps without a motion
    ASSERT_TRUE(window->getXournal()->onKeyPressEvent(KeyEvent{GDK_KEY_Shift_L, GdkModifierType(0), nullptr}));
    {
        const auto& e = shown()->getPoints()[1];
        const double step = std::atan2(e.y - 100, e.x - 100) / (std::numbers::pi / 12);
        EXPECT_NEAR(step, std::round(step), 1e-9) << "snapped to 15 degrees";
        EXPECT_NEAR(std::hypot(e.x - 100, e.y - 100), std::hypot(170, 90), 1e-6);
    }
    // And let go again: free
    ASSERT_TRUE(window->getXournal()->onKeyReleaseEvent(KeyEvent{GDK_KEY_Shift_L, GDK_SHIFT_MASK, nullptr}));
    expectPoint(shown()->getPoints()[1], {270, 190}, "free again");

    selection()->mouseUp();
}

TEST_F(EndpointHandle, AnInputSequenceCancelMidDragPutsTheEndBack) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);

    auto* view = window->getXournal();
    auto* display = gtk_widget_get_display(view->getWidget());
    auto* pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(display));
    InjectedMouse mouse(GTK_XOURNAL(view->getWidget())->input);
    const auto origin = pageView->getPixelPosition();
    InputEvent event;
    event.device = pointer;
    event.deviceClass = INPUT_DEVICE_MOUSE;
    event.deviceId = DeviceId(pointer);
    event.button = 1;
    event.timestamp = 1000;
    auto at = [&](double x, double y) {
        event.absolute = {x, y};
        event.relative = {double(origin.x) + x, double(origin.y) + y};
    };
    at(300, 200);
    event.type = MOTION_EVENT;
    mouse.move(event);
    event.type = BUTTON_PRESS_EVENT;
    mouse.press(event);
    ASSERT_TRUE(selection()->hasHandleDrag());
    at(350, 260);
    event.type = MOTION_EVENT;
    mouse.move(event);
    expectPoint(shown()->getPoints()[1], {350, 260}, "live");

    mouse.cancelActiveInput();  // what a lost grab, a touch taking over or a window leave does
    EXPECT_FALSE(selection()->hasHandleDrag());
    expectPoint(line->getPoints()[1], {300, 200}, "put back");
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());

    // The release that follows changes nothing
    event.type = BUTTON_RELEASE_EVENT;
    mouse.release(event);
    expectPoint(line->getPoints()[1], {300, 200}, "still there");
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(EndpointHandle, DeletingThePageMidDragPutsTheEndBack) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    control->getPageBackgroundChangeController()->insertNewPage(1);
    while (g_main_context_iteration(nullptr, false)) {}
    control->getScrollHandler()->scrollToPage(size_t{0});
    while (g_main_context_iteration(nullptr, false)) {}
    ASSERT_EQ(control->getCurrentPageNo(), 0U);
    pageView = window->getXournal()->getViewFor(0);
    ASSERT_NE(pageView, nullptr);

    Shape* line = addLine(ShapeKind::Line, {100, 100}, {300, 200});
    select(line);
    pressAndDrag({300, 200}, {380, 280});
    expectPoint(shown()->getPoints()[1], {380, 280}, "live");

    control->getPageController().deletePages(
            control->getPageController()
                    .selectedPages());  // the page (and the line with it) stays alive in the undo of the deletion
    EXPECT_EQ(selection(), nullptr);
    expectPoint(line->getPoints()[0], {100, 100}, "start");
    expectPoint(line->getPoints()[1], {300, 200}, "end put back, not left under the pointer");
    UndoRedoController::undo(control.get());  // the page comes back with the line as it was
    expectPoint(line->getPoints()[1], {300, 200}, "after undo");
}

/// The selection has no delete button: the Delete action (the Delete key, the Edit menu, the command palette) removes
/// it, for a Handles look (a line) and a Frame look (a rectangle) alike, and one undo brings it back
TEST_F(EndpointHandle, TheDeleteActionRemovesTheSelection) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    for (const bool line: {true, false}) {
        SCOPED_TRACE(line);
        const Shape* shape = line ? addLine(ShapeKind::Line, {100, 100}, {300, 200}) : addRectangle();
        select(shape);
        // Nothing in the corners around the selection is a button
        const auto box = selection()->getRect();
        EXPECT_EQ(typeAt(box.x + box.width + 16, box.y - 16), CURSOR_SELECTION_NONE);

        control->getActionDatabase()->fireActivateAction(Action::DELETE);
        while (g_main_context_iteration(nullptr, false)) {}
        EXPECT_EQ(selection(), nullptr);
        EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 0U);

        UndoRedoController::undo(control.get());
        EXPECT_EQ(page->getSelectedLayer()->getElementsView().size(), 1U) << "one undo brings it back";
        edit([&](const DocumentWrite& write) { page->getSelectedLayer()->clearNoFree(write); });
        control->getUndoRedoHandler()->clearContents();
    }
}

TEST_F(EndpointHandle, DuplicateSelectionBindsTheCopiesToEachOther) {
    control->getToolController().selectTool(TOOL_SELECT_OBJECT);
    const auto [arrow, box] = addBoundArrow();
    const ShapeId arrowId = arrow->getId(), boxId = box->getId();
    selectAll({arrow, box});
    selection()->copySelection();
    control->clearSelection();

    const Layer* layer = page->getSelectedLayer();
    ASSERT_EQ(shapesOf(layer).size(), 4U);
    // The originals are untouched
    EXPECT_EQ(arrow->getId(), arrowId);
    EXPECT_EQ(box->getId(), boxId);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxId);
    // The copies are bound to each other
    Shape* copyArrow = nullptr;
    Shape* copyBox = nullptr;
    for (Shape* s: shapesOf(layer)) {
        if (s != arrow && s != box) {
            (s->isClosed() ? copyBox : copyArrow) = s;
        }
    }
    ASSERT_NE(copyArrow, nullptr);
    ASSERT_NE(copyBox, nullptr);
    EXPECT_NE(copyBox->getId(), boxId);
    EXPECT_NE(copyArrow->getId(), arrowId);
    EXPECT_EQ(copyArrow->getBinding(ShapeEnd::End).target, copyBox->getId());
}

TEST_F(EndpointHandle, DuplicateOfTheArrowAloneIsUnbound) {
    control->getToolController().selectTool(TOOL_SELECT_OBJECT);
    const auto [arrow, box] = addBoundArrow();
    selectAll({arrow});
    selection()->copySelection();
    control->clearSelection();

    ASSERT_EQ(shapesOf(page->getSelectedLayer()).size(), 3U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId()) << "the original stays bound";
    for (const Shape* s: shapesOf(page->getSelectedLayer())) {
        if (s != arrow && !s->isClosed()) {
            EXPECT_EQ(s->getBinding(ShapeEnd::End).target, 0U);
        }
    }
}

TEST_F(EndpointHandle, PasteBindsTheCopiesToEachOtherAndLeavesTheOriginals) {
    control->getToolController().selectTool(TOOL_SELECT_OBJECT);
    const auto [arrow, box] = addBoundArrow();
    const ShapeId boxId = box->getId();
    selectAll({arrow, box});
    copyAndPaste();
    control->clearSelection();

    const Layer* layer = page->getSelectedLayer();
    ASSERT_EQ(shapesOf(layer).size(), 4U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxId);
    EXPECT_EQ(box->getId(), boxId);
    Shape* pastedArrow = nullptr;
    Shape* pastedBox = nullptr;
    for (Shape* s: shapesOf(layer)) {
        if (s != arrow && s != box) {
            (s->isClosed() ? pastedBox : pastedArrow) = s;
        }
    }
    ASSERT_NE(pastedArrow, nullptr);
    ASSERT_NE(pastedBox, nullptr);
    EXPECT_NE(pastedBox->getId(), boxId);
    EXPECT_EQ(pastedArrow->getBinding(ShapeEnd::End).target, pastedBox->getId());
}

TEST_F(EndpointHandle, PasteOfTheArrowAloneIsUnboundAndPasteOfTheTargetAloneChangesNothing) {
    control->getToolController().selectTool(TOOL_SELECT_OBJECT);
    const auto [arrow, box] = addBoundArrow();
    selectAll({arrow});
    copyAndPaste();
    control->clearSelection();
    ASSERT_EQ(shapesOf(page->getSelectedLayer()).size(), 3U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    for (const Shape* s: shapesOf(page->getSelectedLayer())) {
        if (s != arrow && !s->isClosed()) {
            EXPECT_EQ(s->getBinding(ShapeEnd::End).target, 0U) << "the pasted arrow has no target";
        }
    }

    selectAll({box});
    copyAndPaste();
    control->clearSelection();
    EXPECT_EQ(shapesOf(page->getSelectedLayer()).size(), 4U);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId()) << "still bound to the original target";
}

TEST_F(EndpointHandle, DuplicateLayerRebindsTheCopyToItsOwnTarget) {
    const auto [arrow, box] = addBoundArrow();
    const ShapeId boxId = box->getId();
    control->getLayerController()->copyCurrentLayer();
    ASSERT_EQ(page->getLayerCount(), 2U);

    // The original is the layer that still holds the first target
    const Layer* original = page->getLayersView()[0];
    const Layer* copy = page->getLayersView()[1];
    if (arrowAndBox(copy).second->getId() == boxId) {
        std::swap(original, copy);
    }
    ASSERT_EQ(shapesOf(copy).size(), 2U);
    ASSERT_EQ(shapesOf(original).size(), 2U);
    const auto [copyArrow, copyBox] = arrowAndBox(copy);
    EXPECT_NE(copyBox->getId(), boxId);
    EXPECT_EQ(copyArrow->getBinding(ShapeEnd::End).target, copyBox->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxId);
    EXPECT_EQ(box->getId(), boxId);
}

TEST_F(EndpointHandle, DuplicatePageRebindsTheCopyToItsOwnTarget) {
    const auto [arrow, box] = addBoundArrow();
    const ShapeId boxId = box->getId();
    control->getPageController().duplicatePages(control->getPageController().selectedPages());
    Document* doc = control->getDocument();
    ASSERT_EQ(doc->getPageCount(), 2U);

    const auto [copyArrow, copyBox] = arrowAndBox(doc->getPage(1)->getLayersView()[0]);
    EXPECT_NE(copyBox->getId(), boxId);
    EXPECT_EQ(copyArrow->getBinding(ShapeEnd::End).target, copyBox->getId());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, boxId);
}

TEST_F(EndpointHandle, DragOntoShapeBindsAndUndo) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    // Box centred at (400, 300), 80 x 60 (x in [360, 440], y in [270, 330])
    Shape* box = addRectangle();
    Shape* arrow = addLine(ShapeKind::Arrow, {100, 300}, {250, 300});
    ASSERT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    select(arrow);

    // Drag free end into the box's left border band (x = 364, outline at x = 360)
    pressAndDrag({250, 300}, {364, 300});
    EXPECT_EQ(shown()->getBinding(ShapeEnd::End).target, box->getId());
    const P expected = xoj::shape::boundPoint(*box, {100, 300});
    expectPoint(shown()->getPoints()[1], expected, "live bound landing point");
    selection()->mouseUp();

    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    expectPoint(arrow->getPoints()[1], expected, "bound landing point after release");
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());

    // One undo restores both the old point and the unbound state
    UndoRedoController::undo(control.get());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    expectPoint(arrow->getPoints()[1], {250, 300}, "undo restores free end");

    UndoRedoController::redo(control.get());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    expectPoint(arrow->getPoints()[1], expected, "redo restores bound end");
}

TEST_F(EndpointHandle, DragAwayUnbinds) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto [arrow, box] = addBoundArrow();
    const P boundEnd = xoj::shape::boundPoint(*box, {100, 300});
    edit([&] { arrow->setPoints({{100, 300}, boundEnd}); });
    ASSERT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    select(arrow);

    // Drag bound end well away from the box
    drag(boundEnd, {220, 180});
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    expectPoint(arrow->getPoints()[1], {220, 180}, "free end where dropped");
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());

    // Undo rebinds and restores the exact point
    UndoRedoController::undo(control.get());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    expectPoint(arrow->getPoints()[1], boundEnd, "undo restores binding and point");
}

TEST_F(EndpointHandle, CtrlSuppressesBindingAndUnbindsDuringDrag) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto [arrow, box] = addBoundArrow();
    const P boundEnd = xoj::shape::boundPoint(*box, {100, 300});
    edit([&] { arrow->setPoints({{100, 300}, boundEnd}); });
    ASSERT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    select(arrow);

    // Drag into the box's left border band while holding Ctrl: suppresses binding and unbinds on release
    pressAndDrag(boundEnd, {364, 300});
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    selection()->mouseUp({.ctrl = true});
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    expectPoint(arrow->getPoints()[1], {364, 300}, "free end placed in box border band when Ctrl held");

    // Undo rebinds and restores the old bound point
    UndoRedoController::undo(control.get());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    expectPoint(arrow->getPoints()[1], boundEnd, "undo restores binding after Ctrl unbind");
}

TEST_F(EndpointHandle, OppositeEndReAimsWhenDraggingBoundArrow) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto [arrow, box] = addBoundArrow();
    const P startPt{100, 300};
    const P boundEnd = xoj::shape::boundPoint(*box, startPt);
    edit([&] { arrow->setPoints({startPt, boundEnd}); });
    select(arrow);

    // Drag the free start end vertically: the bound end must re-aim towards the new start point
    const P newStart{400, 100};
    drag(startPt, newStart);
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    const P expectedEnd = xoj::shape::boundPoint(*box, newStart);
    expectPoint(arrow->getPoints()[0], newStart, "start moved");
    expectPoint(arrow->getPoints()[1], expectedEnd, "bound end re-aimed towards new start");

    UndoRedoController::undo(control.get());
    expectPoint(arrow->getPoints()[0], startPt, "undo restores start");
    expectPoint(arrow->getPoints()[1], boundEnd, "undo restores original bound end");
}

TEST_F(EndpointHandle, DropBoundEndBackOnSameTargetStaysBound) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto [arrow, box] = addBoundArrow();
    const P boundEnd = xoj::shape::boundPoint(*box, {100, 300});
    edit([&] { arrow->setPoints({{100, 300}, boundEnd}); });
    select(arrow);

    // Drag onto the same target box's right border band (x = 436, outline at x = 440)
    drag(boundEnd, {436, 310});
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    ASSERT_TRUE(arrow->getBinding(ShapeEnd::End).anchor.has_value());
    const P expected = xoj::shape::anchoredBoundPoint(*box, xoj::shape::computeAnchor(*box, {436, 310}));
    expectPoint(arrow->getPoints()[1], expected, "anchored perimeter landing point on same target");
}

TEST_F(EndpointHandle, LessThanAPixelClickRestoresBindingAndNoUndo) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    auto [arrow, box] = addBoundArrow();
    const P boundEnd = xoj::shape::boundPoint(*box, {100, 300});
    edit([&] { arrow->setPoints({{100, 300}, boundEnd}); });
    select(arrow);

    // Tiny move (< 1 px) even with Ctrl held restores the exact bound state and pushes no undo step
    pressAndDrag(boundEnd, {boundEnd.x + 0.3, boundEnd.y + 0.2});
    selection()->mouseUp({.ctrl = true});
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    expectPoint(arrow->getPoints()[1], boundEnd, "restored exactly");
}

TEST_F(EndpointHandle, DragOntoShapeCancelRestoresUnbound) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    Shape* box = addRectangle();
    Shape* arrow = addLine(ShapeKind::Arrow, {100, 300}, {250, 300});
    ASSERT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    select(arrow);

    pressAndDrag({250, 300}, {364, 300});
    EXPECT_EQ(shown()->getBinding(ShapeEnd::End).target, box->getId());
    ASSERT_TRUE(window->getXournal()->onKeyPressEvent(KeyEvent{GDK_KEY_Escape, GdkModifierType(0), nullptr}));
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, 0U);
    expectPoint(arrow->getPoints()[1], {250, 300}, "cancel restores unbound point");
    EXPECT_FALSE(control->getUndoRedoHandler()->canUndo());
}

TEST_F(EndpointHandle, ShiftSnapWithBoundOppositeEndSnapsAboutTargetCentre) {
    control->getToolController().selectTool(TOOL_SMART_SELECT);
    // Box centred at (400, 300), 80 x 60
    auto [arrow, box] = addBoundArrow();
    const P startPt{100, 300};
    const P boundEnd = xoj::shape::boundPoint(*box, startPt);
    edit([&] { arrow->setPoints({startPt, boundEnd}); });
    select(arrow);

    // Drag the free start end with Shift held to an off-grid angle
    pressAndDrag(startPt, {200, 120}, /*shift=*/true);
    selection()->mouseUp({.shift = true});
    EXPECT_EQ(arrow->getBinding(ShapeEnd::End).target, box->getId());
    const auto& p0 = arrow->getPoints()[0];
    const auto& p1 = arrow->getPoints()[1];
    const double step = std::atan2(p0.y - p1.y, p0.x - p1.x) / (std::numbers::pi / 12.0);
    EXPECT_NEAR(step, std::round(step), 1e-6) << "final arrow angle must be a true 15° multiple";
}
