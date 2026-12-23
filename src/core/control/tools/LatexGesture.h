/*
 * Xournal++
 *
 * A click of the LaTeX tool: the formula dialog opens on release
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "InputHandler.h"  // for InputHandler

class LatexGesture: public InputHandler {
public:
    using InputHandler::InputHandler;

    void onButtonPressEvent(const PositionInputData&, double) override {}
    bool onMotionNotifyEvent(const PositionInputData&, double) override { return false; }
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override {}
};
