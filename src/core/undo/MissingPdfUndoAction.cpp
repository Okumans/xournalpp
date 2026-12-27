#include "MissingPdfUndoAction.h"

#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "gui/MainWindow.h"   // for MainWindow
#include "gui/XournalView.h"  // for XournalView
#include "model/Document.h"   // for Document
#include "model/DocumentChangeType.h"  // for DOCUMENT_CHANGE_PDF_BOOKMARKS
#include "model/DocumentWrite.h"       // for DocumentWrite
#include "model/PageType.h"   // for PageTypeFormat
#include "model/XojPage.h"    // for XojPage
#include "undo/UndoAction.h"  // for UndoAction
#include "util/i18n.h"        // for _

MissingPdfUndoAction::MissingPdfUndoAction(const fs::path& oldFilepath, bool oldAttachPdf):
        UndoAction("MissingPdfUndoAction"), filepath(oldFilepath), attachPdf(oldAttachPdf) {}

MissingPdfUndoAction::~MissingPdfUndoAction() = default;

auto MissingPdfUndoAction::takeBack(const DocumentWrite& write) -> bool {
    Document& doc = write.getDocument();
    fs::path redoFilepath = doc.getPdfFilepath();
    const bool redoAttachPdf = doc.isAttachPdf();

    doc.resetPdf();
    doc.setPdfAttributes(this->filepath, this->attachPdf);

    this->filepath = std::move(redoFilepath);
    this->attachPdf = redoAttachPdf;
    this->read = false;
    return true;
}

auto MissingPdfUndoAction::repeat(const DocumentWrite& write) -> bool {
    Document& doc = write.getDocument();
    fs::path undoFilepath = doc.getPdfFilepath();
    const bool undoAttachPdf = doc.isAttachPdf();

    this->read = doc.readPdf(write, this->filepath, false, this->attachPdf);

    this->filepath = std::move(undoFilepath);
    this->attachPdf = undoAttachPdf;
    return true;
}

void MissingPdfUndoAction::tell(Control* control) {
    if (this->read) {
        control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_BOOKMARKS);
    }
    control->getWindow()->getXournal()->recreatePdfCache();

    const Document* doc = control->getDocument();
    for (size_t p = 0; p < doc->getPageCount(); p++) {
        if (doc->getPage(p)->getBackgroundType().format == PageTypeFormat::Pdf) {
            control->firePageChanged(p);
        }
    }
}

auto MissingPdfUndoAction::getText() -> std::string { return _("Replace missing PDF"); }
