/*
 * Xournal++
 *
 * A press of the Play Object tool: plays the recording under the pointer
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "InputHandler.h"  // for InputHandler

class XojPageView;

class PlayObjectGesture: public InputHandler {
public:
    PlayObjectGesture(Control* control, const PageRef& page, XojPageView& view):
            InputHandler(control, page), view(view) {}

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData&, double) override { return false; }
    void onButtonReleaseEvent(const PositionInputData&, double) override {}
    void onSequenceCancelEvent() override {}

private:
    XojPageView& view;
};
