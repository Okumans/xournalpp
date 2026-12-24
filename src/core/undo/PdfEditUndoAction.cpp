#include "PdfEditUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include <glib.h>  // for g_warning

#include "control/Control.h"           // for Control
#include "model/Document.h"            // for Document
#include "model/DocumentChangeType.h"  // for DOCUMENT_CHANGE_PDF_UPDATED

PdfEditUndoAction::PdfEditUndoAction(PdfEditRecord record, std::string text):
        UndoAction("PdfEditUndoAction"), record(std::move(record)), text(std::move(text)) {}

auto PdfEditUndoAction::undo(Control* control) -> bool {
    std::string error;
    {
        std::unique_lock<Document> lock(*control->getDocument());
        if (!this->record.undo(*control->getDocument(), error)) {
            g_warning("PdfEditUndoAction::undo(): %s", error.c_str());
            return false;
        }
    }
    control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    this->undone = true;
    return true;
}

auto PdfEditUndoAction::redo(Control* control) -> bool {
    std::string error;
    {
        std::unique_lock<Document> lock(*control->getDocument());
        if (!this->record.redo(*control->getDocument(), error)) {
            g_warning("PdfEditUndoAction::redo(): %s", error.c_str());
            return false;
        }
    }
    control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    this->undone = false;
    return true;
}

auto PdfEditUndoAction::getText() -> std::string { return this->text; }
