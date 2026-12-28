/*
 * Xournal++
 *
 * A press of the Select Object tool: selects the element under the pointer, and is done
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "InputHandler.h"  // for InputHandler

class XojPageView;

class SelectObjectGesture: public InputHandler {
public:
    SelectObjectGesture(Control* control, const PageRef& page, XojPageView& view):
            InputHandler(control, page), view(view) {}

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool isFinished() const override { return true; }
    bool onMotionNotifyEvent(const PositionInputData&, double) override { return false; }
    void onButtonReleaseEvent(const PositionInputData&, double) override {}
    void onSequenceCancelEvent() override {}

private:
    XojPageView& view;
};
