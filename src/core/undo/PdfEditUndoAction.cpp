#include "PdfEditUndoAction.h"

#include <utility>  // for move

#include <glib.h>  // for g_warning

#include "control/Control.h"           // for Control
#include "model/DocumentChangeType.h"  // for DOCUMENT_CHANGE_PDF_UPDATED

PdfEditUndoAction::PdfEditUndoAction(PdfEditRecord record, std::string text):
        UndoAction("PdfEditUndoAction"), record(std::move(record)), text(std::move(text)) {}

auto PdfEditUndoAction::takeBack(const DocumentWrite& write) -> bool {
    std::string error;
    this->changed = this->record.undo(write, error);
    if (!this->changed) {
        g_warning("PdfEditUndoAction::takeBack(): %s", error.c_str());
    }
    return this->changed;
}

auto PdfEditUndoAction::repeat(const DocumentWrite& write) -> bool {
    std::string error;
    this->changed = this->record.redo(write, error);
    if (!this->changed) {
        g_warning("PdfEditUndoAction::repeat(): %s", error.c_str());
    }
    return this->changed;
}

void PdfEditUndoAction::tell(Control* control) {
    if (this->changed) {
        control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    }
}

auto PdfEditUndoAction::getText() -> std::string { return this->text; }
