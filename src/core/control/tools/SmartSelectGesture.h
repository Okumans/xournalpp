/*
 * Xournal++
 *
 * A press of Smart Select: takes hold of the element there, or becomes a box or a selection of PDF text when it moves
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "InputHandler.h"  // for InputHandler

class XojPageView;

class SmartSelectGesture: public InputHandler {
public:
    SmartSelectGesture(Control* control, const PageRef& page, XojPageView& view):
            InputHandler(control, page), view(view) {}

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override {}  // Undecided: nothing has been done
    bool abandon() override { return true; }

    /// An element was under the press: the selection has the drag
    bool isFinished() const override { return tookElement; }
    std::unique_ptr<InputHandler> successor() override;

private:
    XojPageView& view;
    double startX = 0;  ///< in page coordinates
    double startY = 0;
    bool shift = false;  ///< at the press: a box, which adds to the selection
    bool alt = false;    ///< at the press: PDF text, whatever is under the pointer
    bool tookElement = false;
    std::unique_ptr<InputHandler> next;
};
