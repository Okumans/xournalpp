#include "EraseGesture.h"

#include <memory>   // for unique_ptr
#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"                 // for Control
#include "control/ToolHandler.h"             // for ToolHandler
#include "control/canvastool/CanvasTool.h"   // for CanvasTool
#include "gui/inputdevices/PositionInputData.h"
#include "model/Document.h"       // for Document
#include "undo/UndoAction.h"      // for UndoAction
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler

EraseGesture::EraseGesture(Control* control, const PageRef& page, LegacyRedrawable* view,
                           const xoj::canvastool::CanvasTool& tool):
        InputHandler(control, page),
        eraser(control->getUndoRedoHandler(), control->getDocument(), page, control->getToolHandler(), view),
        tool(tool) {}

void EraseGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    eraser.erase(pos.x / zoom, pos.y / zoom);
}

bool EraseGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    // A button of the stylus can change the tool or the eraser mode during the drag
    ToolHandler* tools = control->getToolHandler();
    if (&tools->activeCanvasTool() != &tool || tools->getEraserType() == ERASER_TYPE_WHITEOUT) {
        return false;
    }
    eraser.erase(pos.x / zoom, pos.y / zoom);
    return true;
}

bool EraseGesture::abandon() {
    eraser.revert(control);
    return true;
}

void EraseGesture::finish() {
    Document* doc = control->getDocument();
    std::unique_ptr<UndoAction> undoAction;
    {
        std::unique_lock<Document> lock(*doc);
        undoAction = eraser.finalize();
    }
    if (undoAction) {
        control->getUndoRedoHandler()->addUndoAction(std::move(undoAction));
    }
}
