/*
 * Xournal++
 *
 * A drag over the text of a PDF page: marks it, and shows the bar for it. A double press takes the word, a triple press
 * the line
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "pdf/base/XojPdfPage.h"  // for XojPdfPageSelectionStyle

#include "InputHandler.h"  // for InputHandler

class PdfElemSelection;
class PdfFloatingToolbox;
class XojPageView;

/// What is selected belongs to the bar (PdfFloatingToolbox) and stays when the gesture is over
class PdfTextGesture: public InputHandler {
public:
    PdfTextGesture(Control* control, const PageRef& page, XojPageView& view, XojPdfPageSelectionStyle style):
            InputHandler(control, page), view(view), style(style) {}

    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonDoublePressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonTriplePressEvent(const PositionInputData& pos, double zoom) override;
    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override;
    bool abandon() override;

private:
    PdfFloatingToolbox& toolbox() const;
    /// The selection while the button is down, or nullptr
    PdfElemSelection* unfinished() const;
    void start(double x, double y);
    /// The press was on what is selected already, and brought the bar back: now something else is wanted of it
    void startAgain(const PositionInputData& pos, double zoom);
    void select(const PositionInputData& pos, double zoom, XojPdfPageSelectionStyle style);

    XojPageView& view;
    const XojPdfPageSelectionStyle style;
};
