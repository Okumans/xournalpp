#include "SelectObjectGesture.h"

#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData

#include "SelectOnPage.h"  // for selectAt

void SelectObjectGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    xoj::select::selectAt(this->view, pos.x / zoom, pos.y / zoom, pos.isShiftDown(), false);
}
