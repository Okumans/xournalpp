/*
 * Xournal++
 *
 * A drag in the text which is edited: places the cursor and marks text. A double press takes the word, a triple press
 * the paragraph
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "InputHandler.h"  // for InputHandler

class XojPageView;

/**
 * The editor belongs to the page view and stays when the gesture is over. It can also be closed in the middle (Escape),
 * so the gesture asks for it in every event.
 */
class TextGesture: public InputHandler {
public:
    TextGesture(Control* control, const PageRef& page, XojPageView& view): InputHandler(control, page), view(view) {}

    /// Opens an editor if there is none at this place
    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonDoublePressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonTriplePressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override;
    bool abandon() override { return true; }  // The editor goes with the view

private:
    XojPageView& view;
};
