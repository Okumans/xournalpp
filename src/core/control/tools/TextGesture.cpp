#include "TextGesture.h"

#include "gui/PageView.h"                        // for XojPageView
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData

#include "TextEditor.h"  // for TextEditor

void TextGesture::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    this->view.startText(pos.x / zoom, pos.y / zoom);
    this->view.getTextEditor()->mousePressed(pos.x / zoom, pos.y / zoom);
}

void TextGesture::onButtonDoublePressEvent(const PositionInputData&, double) {
    if (auto* editor = this->view.getTextEditor()) {
        editor->selectAtCursor(TextEditor::SelectType::WORD);
    }
}

void TextGesture::onButtonTriplePressEvent(const PositionInputData&, double) {
    if (auto* editor = this->view.getTextEditor()) {
        editor->selectAtCursor(TextEditor::SelectType::PARAGRAPH);
    }
}

bool TextGesture::onMotionNotifyEvent(const PositionInputData& pos, double zoom) {
    if (auto* editor = this->view.getTextEditor()) {
        editor->mouseMoved(pos.x / zoom, pos.y / zoom);
    }
    return false;  // The page view shows the pointer for the editor
}

void TextGesture::onButtonReleaseEvent(const PositionInputData&, double) { onSequenceCancelEvent(); }

void TextGesture::onSequenceCancelEvent() {
    if (auto* editor = this->view.getTextEditor()) {
        editor->mouseReleased();
    }
}
