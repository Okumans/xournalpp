/*
 * Xournal++
 *
 * What happens to a running gesture when something else edits the document (undo, redo, another command) or takes the
 * input away
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../PageViewTestPeer.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ToolHandler.h"
#include "control/layer/LayerController.h"
#include "model/DocumentWrite.h"
#include "model/Element.h"
#include "undo/UndoRedoHandler.h"

#include "ToolFixture.h"

namespace {

class GestureInterruptionGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        if (control) {
            tearDown();
        }
    }

    void press(double x, double y) { view->onButtonPressEvent(pos(x, y)); }
    void move(double x, double y) { view->onMotionNotifyEvent(pos(x, y)); }
    void release(double x, double y) { view->onButtonReleaseEvent(pos(x, y)); }

    void drag(double x1, double y1, double x2, double y2) {
        press(x1, y1);
        move((x1 + x2) / 2, (y1 + y2) / 2);
        move(x2, y2);
        release(x2, y2);
    }

    /// Two pen strokes, each an undo step
    void drawTwo() {
        choose(TOOL_PEN);
        drag(100, 200, 500, 200);
        drag(100, 400, 500, 400);
    }

    void activate(Action action) {
        control->getActionDatabase()->fireActivateAction(action);
        pump();
    }

    /// Every element of the layer as "left,top,right,bottom", in the layer's order
    std::string elements() const {
        std::string out;
        for (const Element* e: page->getSelectedLayer()->getElementsView()) {
            const auto box = e->getBoundingBox();
            auto n = [](double v) { return std::to_string(std::lround(v / 5) * 5); };
            out += "[" + n(box.x) + "," + n(box.y) + "," + n(box.x + box.width) + "," + n(box.y + box.height) + "]";
        }
        return out;
    }

    std::string undone() {
        activate(Action::UNDO);
        return elements();
    }
    std::string redone() {
        activate(Action::REDO);
        return elements();
    }

    std::string gesture() { return PageViewTestPeer::gesture(view, control.get()); }

    /// Erases across the upper stroke and undoes in the middle of the drag
    void undoWhileErasing(EraserType type) {
        drawTwo();
        const std::string both = elements();
        choose(TOOL_ERASER);
        control->getToolHandler()->setEraserType(type);
        press(300, 150);
        move(300, 200);
        activate(Action::UNDO);
        EXPECT_EQ(gesture(), "");
        move(320, 250);
        release(320, 250);
        // The erasure ended where the undo came, and the undo took it back: nothing is in pieces or lost
        EXPECT_EQ(elements(), both);
        const std::string erased = redone();
        EXPECT_NE(erased, both);
        EXPECT_EQ(undone(), both);
        // The history under it is intact
        undone();
        EXPECT_EQ(undone(), "");
        redone();
        EXPECT_EQ(redone(), both);
        EXPECT_EQ(redone(), erased);
    }
};

TEST_F(GestureInterruptionGtk, undoWhileErasingParts) { undoWhileErasing(ERASER_TYPE_DEFAULT); }

TEST_F(GestureInterruptionGtk, undoWhileDeletingStrokes) { undoWhileErasing(ERASER_TYPE_DELETE_STROKE); }

TEST_F(GestureInterruptionGtk, undoWhileWhitingOut) {
    drawTwo();
    const std::string both = elements();
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_WHITEOUT);
    press(300, 150);
    move(300, 200);
    activate(Action::UNDO);
    move(320, 250);
    release(320, 250);
    // A running stroke is cancelled like by any other interruption; the undo takes the last finished one
    EXPECT_EQ(elementCount(), 1U);
    EXPECT_EQ(redone(), both);
}

TEST_F(GestureInterruptionGtk, undoWhileMovingSpaceApart) {
    drawTwo();
    const std::string both = elements();
    choose(TOOL_VERTICAL_SPACE);
    press(50, 300);
    move(50, 360);
    activate(Action::UNDO);
    move(50, 380);
    release(50, 380);
    EXPECT_EQ(gesture(), "");
    // The space made so far was one step, which the undo took back
    EXPECT_EQ(elements(), both);
    const std::string moved = redone();
    EXPECT_NE(moved, both);
    EXPECT_EQ(undone(), both);
}

TEST_F(GestureInterruptionGtk, redoWhileErasingEndsTheErasure) {
    drawTwo();
    activate(Action::UNDO);
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
    press(300, 150);
    move(300, 200);
    const std::string erased = elements();
    activate(Action::REDO);
    release(300, 200);
    // The erasure is a new step: there is nothing left to redo
    EXPECT_EQ(gesture(), "");
    EXPECT_EQ(elementCount(), 2U);
    EXPECT_FALSE(control->getUndoRedoHandler()->canRedo());
    undone();
    EXPECT_EQ(elementCount(), 1U);
}

TEST_F(GestureInterruptionGtk, undoWhileDrawing) {
    drawTwo();
    const std::string both = elements();
    for (auto [type, drawing]:
         {std::pair{TOOL_PEN, DRAWING_TYPE_DEFAULT}, std::pair{TOOL_PEN, DRAWING_TYPE_COORDINATE_SYSTEM},
          std::pair{TOOL_HIGHLIGHTER, DRAWING_TYPE_DEFAULT}, std::pair{TOOL_SHAPE, DRAWING_TYPE_DEFAULT}}) {
        SCOPED_TRACE(std::to_string(type) + "/" + std::to_string(drawing));
        choose(type);
        if (type != TOOL_SHAPE) {
            control->getToolHandler()->setDrawingType(drawing);
        }
        press(100, 600);
        move(300, 650);
        activate(Action::UNDO);
        move(400, 700);
        release(400, 700);
        EXPECT_EQ(gesture(), "");
        EXPECT_EQ(elementCount(), 1U);
        EXPECT_EQ(redone(), both);
    }
}

TEST_F(GestureInterruptionGtk, undoWhileEditingASpline) {
    drawTwo();
    const std::string both = elements();
    control->getToolHandler()->setDrawingType(DRAWING_TYPE_SPLINE);
    press(100, 600);
    release(100, 600);
    press(300, 650);
    move(310, 660);
    activate(Action::UNDO);
    release(310, 660);
    EXPECT_EQ(gesture(), "");
    // The spline was finished and the undo took it back
    EXPECT_EQ(elements(), both);
    redone();
    EXPECT_EQ(elementCount(), 3U);
}

TEST_F(GestureInterruptionGtk, undoWhileDraggingASelection) {
    for (auto type: {CURSOR_SELECTION_MOVE, CURSOR_SELECTION_BOTTOM_RIGHT, CURSOR_SELECTION_ROTATE}) {
        SCOPED_TRACE(static_cast<int>(type));
        control->getUndoRedoHandler()->clearContents();
        while (elementCount()) {
            edit([&](const DocumentWrite& write) {
                page->getSelectedLayer()->removeElement(write, *page->getSelectedLayer()->getElementsView().begin());
            });
        }
        drawTwo();
        const std::string both = elements();
        choose(TOOL_SELECT_OBJECT);
        press(300, 200);
        release(300, 200);
        EditSelection* selection = xournal->getSelection();
        ASSERT_NE(selection, nullptr);
        selection->mouseDown(type, 300, 200);
        selection->mouseMove(360, 280, false, false);
        activate(Action::UNDO);
        // The drag is taken back, then the last stroke is undone
        control->clearSelection();
        EXPECT_EQ(elementCount(), 1U);
        EXPECT_EQ(redone(), both);
        control->clearSelection();
        control->getUndoRedoHandler()->undo();
        control->getUndoRedoHandler()->undo();
        EXPECT_EQ(elements(), "");
        control->getUndoRedoHandler()->redo();
        control->getUndoRedoHandler()->redo();
        EXPECT_EQ(elements(), both);
    }
}

/// A move which went on to another page is taken back to the page it started on
TEST_F(GestureInterruptionGtk, undoWhileDraggingASelectionToAnotherPage) {
    control->getPageBackgroundChangeController()->insertNewPage(1, false);
    pump();
    drawTwo();
    const std::string both = elements();
    choose(TOOL_SELECT_OBJECT);
    press(300, 200);
    release(300, 200);
    EditSelection* selection = xournal->getSelection();
    ASSERT_NE(selection, nullptr);
    selection->mouseDown(CURSOR_SELECTION_MOVE, 300, 200);
    selection->mouseMove(300, xournal->getViewFor(1)->getPixelPosition().y - view->getPixelPosition().y + 200, false,
                         false);
    ASSERT_EQ(selection->getView(), xournal->getViewFor(1));
    activate(Action::UNDO);
    control->clearSelection();
    EXPECT_EQ(elementCount(), 1U);
    EXPECT_EQ(control->getDocument()->getPage(1)->getSelectedLayer()->getElementsView().size(), 0U);
    EXPECT_EQ(redone(), both);
}

TEST_F(GestureInterruptionGtk, undoWhileSelectingABoxOrLasso) {
    drawTwo();
    const std::string both = elements();
    for (ToolType type: {TOOL_SELECT_RECT, TOOL_SELECT_REGION}) {
        SCOPED_TRACE(static_cast<int>(type));
        choose(type);
        press(50, 150);
        move(550, 450);
        activate(Action::UNDO);
        release(550, 450);
        EXPECT_EQ(gesture(), "");
        EXPECT_EQ(xournal->getSelection(), nullptr);
        EXPECT_EQ(elementCount(), 1U);
        EXPECT_EQ(redone(), both);
        control->clearSelection();
    }
}

/// A selection which was interrupted is gone: the next box starts where it is pressed
TEST_F(GestureInterruptionGtk, cancelledBoxOrLassoIsForgotten) {
    drawTwo();
    const std::vector<std::pair<const char*, std::function<void()>>> interruptions{
            {"sequence cancel", [&] { view->onSequenceCancelEvent(device); }},
            {"tool change", [&] { view->cancelActiveToolInput(); }},
            {"view goes away", [&] { view->abandonGesture(); }},
    };
    for (ToolType type:
         {TOOL_SELECT_RECT, TOOL_SELECT_REGION, TOOL_SELECT_MULTILAYER_RECT, TOOL_SELECT_MULTILAYER_REGION}) {
        for (const auto& [name, interrupt]: interruptions) {
            SCOPED_TRACE(std::string(name) + " " + std::to_string(type));
            choose(type);
            press(50, 150);
            move(200, 180);
            interrupt();
            EXPECT_EQ(gesture(), "");
            // Around the lower stroke only
            press(50, 350);
            move(550, 350);
            move(550, 450);
            move(50, 450);
            if (type == TOOL_SELECT_RECT || type == TOOL_SELECT_MULTILAYER_RECT) {
                move(550, 450);
            }
            release(type == TOOL_SELECT_RECT || type == TOOL_SELECT_MULTILAYER_RECT ? 550 : 50, 450);
            EditSelection* selection = xournal->getSelection();
            ASSERT_NE(selection, nullptr);
            EXPECT_EQ(selection->getElementsView().size(), 1U);
            control->clearSelection();
        }
    }
}

/// The click makes the layer of the element the active one, which needs the document for itself
TEST_F(GestureInterruptionGtk, aClickAcrossLayersDoesNotWaitForItself) {
    drawTwo();
    activate(Action::LAYER_NEW_ABOVE_CURRENT);
    for (ToolType type: {TOOL_SELECT_MULTILAYER_RECT, TOOL_SELECT_MULTILAYER_REGION}) {
        SCOPED_TRACE(static_cast<int>(type));
        control->getLayerController()->switchToLay(control->getLayerController()->getCurrentPage(), 2);
        choose(type);
        press(300, 200);
        release(300, 200);
        ASSERT_NE(xournal->getSelection(), nullptr);
        EXPECT_EQ(xournal->getSelection()->getElementsView().size(), 1U);
        EXPECT_EQ(page->getSelectedLayerId(), 1U);
    }
}

/// Commands other than undo which edit the layer end an eraser or vertical space drag first
TEST_F(GestureInterruptionGtk, commandsWhileAGestureHoldsElements) {
    struct Command {
        const char* name;
        std::function<void()> run;
    };
    const std::vector<Command> commands{
            {"select all", [&] { activate(Action::SELECT_ALL); }},
            {"new layer", [&] { activate(Action::LAYER_NEW_ABOVE_CURRENT); }},
            {"layer command from a widget", [&] { control->getLayerController()->addNewLayer(false); }},
            {"layer switch by key", [&] { activate(Action::LAYER_GOTO_PREVIOUS); }},
            {"layer switch by a plugin",
             [&] { control->getLayerController()->switchToLay(control->getLayerController()->getCurrentPage(), 0); }},
    };
    for (ToolType type: {TOOL_ERASER, TOOL_VERTICAL_SPACE}) {
        for (const auto& command: commands) {
            SCOPED_TRACE(std::string(command.name) + " " + std::to_string(type));
            control->clearSelection();
            drawTwo();
            choose(type);
            if (type == TOOL_ERASER) {
                control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
            }
            Layer* layer = page->getSelectedLayer();
            press(300, type == TOOL_ERASER ? 150 : 300);
            move(300, type == TOOL_ERASER ? 200 : 360);
            command.run();
            EXPECT_EQ(gesture(), "");
            release(300, 360);
            control->clearSelection();
            EXPECT_GE(layer->getElementsView().size(), 2U);
            control->getLayerController()->switchToLay(control->getLayerController()->getCurrentPage(), 1);
        }
    }
}

/// Should an original leave the layer during an eraser drag after all, the drag's undo step leaves it alone
TEST_F(GestureInterruptionGtk, erasedOriginalWhichLeftTheLayerIsSkipped) {
    drawTwo();
    choose(TOOL_ERASER);
    control->getToolHandler()->setEraserType(ERASER_TYPE_DEFAULT);
    press(300, 150);
    move(300, 200);
    Layer* layer = page->getSelectedLayer();
    ElementPtr taken;
    edit([&](const DocumentWrite& write) {
        taken = std::move(layer->removeElement(write, *layer->getElementsView().begin()).e);
    });
    release(300, 200);
    EXPECT_EQ(elementCount(), 1U);  // the other stroke: no pieces of the one which left
    control->getUndoRedoHandler()->undo();
    EXPECT_EQ(elementCount(), 1U);
    control->getUndoRedoHandler()->redo();
    EXPECT_EQ(elementCount(), 1U);
}

/// The zoom changes while a stroke is being drawn: the points stay where the pointer is
TEST_F(GestureInterruptionGtk, zoomWhileDrawing) {
    for (auto preprocessor: {StrokeStabilizer::Preprocessor::NONE, StrokeStabilizer::Preprocessor::DEADZONE}) {
        for (auto averaging: {StrokeStabilizer::AveragingMethod::NONE, StrokeStabilizer::AveragingMethod::ARITHMETIC}) {
            SCOPED_TRACE(std::to_string(static_cast<int>(preprocessor)) + "/" +
                         std::to_string(static_cast<int>(averaging)));
            control->getSettings()->setStabilizerPreprocessor(preprocessor);
            control->getSettings()->setStabilizerAveragingMethod(averaging);
            control->getSettings()->setStabilizerFinalizeStroke(true);
            control->getZoomControl()->setZoom(1.0);
            choose(TOOL_PEN);
            press(100, 600);
            move(200, 600);
            control->getZoomControl()->setZoom(2.0);
            pump();
            ASSERT_DOUBLE_EQ(xournal->getZoom(), 2.0);
            for (int x = 410; x <= 600; x += 10) {
                move(x, 1200);  // the same page height, to the right
            }
            release(600, 1200);
            control->getZoomControl()->setZoom(1.0);
            ASSERT_GT(elementCount(), 0U);
            const auto box = (*page->getSelectedLayer()->getElementsView().rbegin())->getBoundingBox();
            EXPECT_NEAR(box.x, 100, 8);
            EXPECT_NEAR(box.x + box.width, 300, 8);
            EXPECT_NEAR(box.y, 600, 8);
            EXPECT_LT(box.height, 16);
        }
    }
}

}  // namespace
