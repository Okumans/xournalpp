#include "LinkGesture.h"

#include "gui/PageView.h"                        // for XojPageView
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "util/safe_casts.h"                     // for round_cast

#include "LinkHandler.h"  // for LinkHandler

bool LinkGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    this->view.startLink().highlight(this->page, round_cast<int>(pos.x / zoom), round_cast<int>(pos.y / zoom),
                                     &this->view);
    return true;
}

void LinkGesture::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    const auto x = round_cast<int>(pos.x / zoom);
    const auto y = round_cast<int>(pos.y / zoom);
    if (this->edits) {
        this->view.startLink().startEditing(this->page, x, y);
    }
    this->view.startLink().select(this->page, x, y, pos.isControlDown(), &this->view);
}
