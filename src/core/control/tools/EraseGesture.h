/*
 * Xournal++
 *
 * A drag of the eraser which deletes (whole strokes or parts of them), as one undo step
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "EraseHandler.h"  // for EraseHandler
#include "InputHandler.h"  // for InputHandler

class LegacyRedrawable;

namespace xoj::canvastool {
class CanvasTool;
}

class EraseGesture: public InputHandler {
public:
    /// @param tool the eraser: nothing more is erased once another tool is active
    EraseGesture(Control* control, const PageRef& page, LegacyRedrawable* view,
                 const xoj::canvastool::CanvasTool& tool);

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData&, double) override { finish(); }
    /// What is erased stays erased
    void onSequenceCancelEvent() override { finish(); }
    bool abandon() override;
    bool holdsElements() const override { return true; }

private:
    void finish();

    EraseHandler eraser;
    const xoj::canvastool::CanvasTool& tool;
};
