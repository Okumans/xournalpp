#include "PdfTextGesture.h"

#include <memory>  // for make_unique

#include "control/Control.h"                        // for Control
#include "control/settings/Settings.h"              // for Settings
#include "gui/MainWindow.h"                         // for MainWindow
#include "gui/PageView.h"                           // for XojPageView
#include "gui/PdfFloatingToolbox.h"                 // for PdfFloatingToolbox
#include "gui/inputdevices/PositionInputData.h"     // for PositionInputData
#include "model/XojPage.h"                          // for XojPage
#include "util/Util.h"                              // for npos
#include "view/overlays/PdfElementSelectionView.h"  // for PdfElementSelectionView

#include "PdfElemSelection.h"  // for PdfElemSelection

PdfFloatingToolbox& PdfTextGesture::toolbox() const { return *this->control->getWindow()->getPdfToolbox(); }

PdfElemSelection* PdfTextGesture::unfinished() const {
    auto* selection = toolbox().getSelection();
    return selection && !selection->isFinalized() ? selection : nullptr;
}

void PdfTextGesture::start(double x, double y) {
    toolbox().dropSelection();
    if (this->page->getPdfPageNr() == npos) {
        return;
    }
    toolbox().selectionStyle = this->style;
    this->view.addOverlayView(std::make_unique<xoj::view::PdfElementSelectionView>(
            toolbox().newSelection(x, y), &this->view,
            this->control->getSettings()->getCanvasColor(CanvasRole::Selection)));
}

void PdfTextGesture::startAgain(const PositionInputData& pos, double zoom) {
    if (!unfinished()) {
        start(pos.x / zoom, pos.y / zoom);
    }
}

void PdfTextGesture::select(const PositionInputData& pos, double zoom, XojPdfPageSelectionStyle style) {
    if (auto* selection = toolbox().getSelection()) {
        toolbox().selectionStyle = style;
        selection->currentPos(pos.x / zoom, pos.y / zoom, style);
    }
}

void PdfTextGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    const double x = pos.x / zoom;
    const double y = pos.y / zoom;
    if (toolbox().hasSelection() && toolbox().isHidden() && toolbox().getSelection()->contains(x, y)) {
        this->view.showPdfToolbox(pos);  // A press on what is selected brings the bar back
        return;
    }
    start(x, y);
}

void PdfTextGesture::onButtonDoublePressEvent(const PositionInputData& pos, double zoom) {
    startAgain(pos, zoom);
    select(pos, zoom, XojPdfPageSelectionStyle::Word);
}

void PdfTextGesture::onButtonTriplePressEvent(const PositionInputData& pos, double zoom) {
    startAgain(pos, zoom);
    select(pos, zoom, XojPdfPageSelectionStyle::Line);
}

bool PdfTextGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    if (unfinished()) {
        select(pos, zoom, toolbox().selectionStyle);
    }
    return true;
}

void PdfTextGesture::onButtonReleaseEvent(const PositionInputData& pos, double) {
    auto* selection = unfinished();
    if (!selection) {
        return;
    }
    if (selection->finalizeSelectionAndRepaint(toolbox().selectionStyle)) {
        this->view.showPdfToolbox(pos);
    } else {
        toolbox().dropSelection();  // The bar is only of use for text
    }
}

void PdfTextGesture::onSequenceCancelEvent() {
    if (unfinished()) {
        toolbox().dropSelection();
    }
}

bool PdfTextGesture::abandon() {
    if (unfinished()) {
        toolbox().cancelSelection();
    }
    return true;
}
