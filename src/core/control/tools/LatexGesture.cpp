#include "LatexGesture.h"

#include "control/LatexController.h"  // for LatexController
#include "gui/inputdevices/PositionInputData.h"

void LatexGesture::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    LatexController::insertLatex(page, control, pos.x / zoom, pos.y / zoom);
}
