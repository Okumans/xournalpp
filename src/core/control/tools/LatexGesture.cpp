#include "LatexGesture.h"

#include "control/Control.h"          // for Control
#include "control/LatexController.h"  // for LatexController
#include "control/Tool.h"             // for Tool
#include "control/ToolHandler.h"      // for ToolHandler
#include "gui/inputdevices/PositionInputData.h"

void LatexGesture::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    // The colour of the tool in use: a button may have one of its own
    LatexController::insertLatex(page, control, pos.x / zoom, pos.y / zoom,
                                 control->getToolHandler()->getActiveTool()->getColor());
}
