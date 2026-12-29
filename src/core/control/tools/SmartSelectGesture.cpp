#include "SmartSelectGesture.h"

#include <algorithm>  // for max
#include <cmath>      // for abs
#include <utility>    // for move

#include "control/Control.h"                     // for Control
#include "gui/MainWindow.h"                      // for MainWindow
#include "gui/PageView.h"                        // for XojPageView
#include "gui/PdfFloatingToolbox.h"              // for PdfFloatingToolbox
#include "gui/XournalView.h"                     // for XournalView
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData

#include "CursorSelectionType.h"  // for CURSOR_SELECTION_MOVE
#include "EditSelection.h"        // for EditSelection
#include "PdfTextGesture.h"       // for PdfTextGesture
#include "SelectAreaGesture.h"    // for SelectAreaGesture
#include "SelectOnPage.h"         // for selectAt

namespace {
/// How far the pointer moves before a press is a drag, in pixels
constexpr double DRAG_THRESHOLD = 10.0;
}  // namespace

void SmartSelectGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    this->startX = pos.x / zoom;
    this->startY = pos.y / zoom;
    this->shift = pos.isShiftDown();
    this->alt = pos.isAltDown();

    if (!this->shift && !this->alt && xoj::select::selectAt(this->view, this->startX, this->startY, false, false)) {
        if (EditSelection* selection = this->view.getXournal()->getSelection()) {
            selection->mouseDown(CURSOR_SELECTION_MOVE, pos.x, pos.y);  // in pixels
        }
        this->control->getWindow()->getPdfToolbox()->dropSelection();
        this->tookElement = true;
    }
}

bool SmartSelectGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    const double x = pos.x / zoom;
    const double y = pos.y / zoom;
    if (std::max(std::abs(x - this->startX), std::abs(y - this->startY)) < DRAG_THRESHOLD / zoom) {
        return true;
    }
    this->control->getWindow()->getPdfToolbox()->dropSelection();
    if (this->alt || (!this->shift && this->view.hasPdfTextAt(this->startX, this->startY))) {
        this->view.getXournal()->clearSelection();
        this->next = std::make_unique<PdfTextGesture>(this->control, this->page, this->view,
                                                      XojPdfPageSelectionStyle::Linear);
    } else {
        if (!this->shift) {
            this->view.getXournal()->clearSelection();
        }
        this->next = std::make_unique<SelectAreaGesture>(
                this->control, this->page, this->view, SelectAreaGesture::Outline::BOX,
                SelectAreaGesture::Layers::ACTIVE,
                this->shift ? SelectAreaGesture::Adds::ALWAYS : SelectAreaGesture::Adds::WITH_SHIFT);
    }
    return true;
}

void SmartSelectGesture::onButtonReleaseEvent(const PositionInputData&, double) {
    if (this->shift && !this->alt) {
        // As in Select Rectangle: adds what is there, or selects it if nothing is selected; on nothing all stays
        xoj::select::selectAt(this->view, this->startX, this->startY, true, false);
    } else {
        this->view.getXournal()->clearSelection();
    }
    this->control->getWindow()->getPdfToolbox()->dropSelection();
}

auto SmartSelectGesture::successor() -> std::unique_ptr<InputHandler> { return std::move(this->next); }
