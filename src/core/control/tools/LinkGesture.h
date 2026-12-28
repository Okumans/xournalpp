/*
 * Xournal++
 *
 * A press of the Link tool: selects the link element there, or makes a new one
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "InputHandler.h"  // for InputHandler

class XojPageView;

class LinkGesture: public InputHandler {
public:
    LinkGesture(Control* control, const PageRef& page, XojPageView& view): InputHandler(control, page), view(view) {}

    void onButtonPressEvent(const PositionInputData&, double) override {}
    void onButtonDoublePressEvent(const PositionInputData&, double) override { edits = true; }
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override {}
    bool abandon() override { return true; }

private:
    XojPageView& view;
    bool edits = false;
};
