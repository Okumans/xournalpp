#include "SaveJob.h"

#include <memory>        // for __shared_ptr_access
#include <system_error>  // for error_code

#include <cairo.h>  // for cairo_create, cairo_destroy
#include <glib.h>   // for g_warning, g_error

#include "control/Control.h"              // for Control
#include "control/jobs/BlockingJob.h"     // for BlockingJob
#include "control/xojfile/LoadHandler.h"  // for LoadHandler
#include "model/Document.h"               // for Document
#include "model/PageRef.h"                // for PageRef
#include "model/PageType.h"               // for PageType
#include "model/XojPage.h"                // for XojPage
#include "pdf/base/XojPdfPage.h"          // for XojPdfPageSPtr, XojPdfPage
#include "util/PathUtil.h"                // for siblingFile
#include "util/XojMsgBox.h"               // for XojMsgBox
#include "util/i18n.h"                    // for FS, _, _F
#include "view/DocumentView.h"            // for DocumentView

#include "filesystem.h"  // for path


SaveJob::SaveJob(Control* control, std::function<void(bool)> callback, std::optional<fs::path> saveAs,
                 std::optional<uint64_t> contentId):
        BlockingJob(control, _("Save")), saveAs(std::move(saveAs)), callback(std::move(callback)) {
    Document* doc = control->getDocument();
    doc->lock_shared();
    this->contentId = contentId.value_or(doc->getContentId());
    this->documentReplaced = doc->getContentId() != this->contentId;
    if (!this->documentReplaced) {
        this->target = this->saveAs.value_or(doc->getFilepath());
        // No need to back up what was at a newly chosen name
        this->createBackup = !this->saveAs && doc->shouldCreateBackupOnSave();
        this->handler.prepareSave(doc, this->target);
        // Taken with the document locked: what is drawn from here on is not in the file
        this->savedState = control->getUndoRedoHandler()->captureState();
    }
    doc->unlock_shared();
}

SaveJob::~SaveJob() = default;

void SaveJob::run() {
    save();

    if (this->control->getWindow()) {
        callAfterRun();
    }
}

void SaveJob::afterRun() {
    if (!this->lastError.empty()) {
        XojMsgBox::showErrorToUser(control->getGtkWindow(), this->lastError);
        callback(false);
    } else if (this->documentReplaced) {
        callback(false);
    } else {
        this->control->resetSavedStatus(this->savedState);
        callback(true);
    }
}

void SaveJob::updatePreview(Control* control) {
    const int previewSize = 128;

    Document* doc = control->getDocument();
    xoj::util::CairoSurfaceSPtr crBuffer;

    doc->lock_shared();
    const uint64_t drawnContent = doc->getContentId();
    if (doc->getPageCount() > 0) {
        PageRef page = doc->getPage(0);

        double width = page->getWidth();
        double height = page->getHeight();

        double zoom = 1;

        if (width < height) {
            zoom = previewSize / height;
        } else {
            zoom = previewSize / width;
        }
        width *= zoom;
        height *= zoom;

        crBuffer.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ceil_cast<int>(width), ceil_cast<int>(height)),
                       xoj::util::adopt);

        cairo_t* cr = cairo_create(crBuffer.get());
        cairo_scale(cr, zoom, zoom);

        xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;

        // We don't have access to a PdfCache on which DocumentView relies for PDF backgrounds.
        // We thus print the PDF background by hand.
        if (page->getBackgroundType().isPdfPage()) {
            auto pgNo = page->getPdfPageNr();
            XojPdfPageSPtr popplerPage = doc->getPdfPage(pgNo);
            if (popplerPage) {
                popplerPage->render(cr);
            }
            flags.showPDF = xoj::view::HIDE_PDF_BACKGROUND;  // Already printed (if any)
        } else {
            flags.forceBackgroundColor = xoj::view::FORCE_AT_LEAST_BACKGROUND_COLOR;
        }

        DocumentView view;
        view.drawPage(page, cr, true /* don't render erasable */, flags);
        cairo_destroy(cr);
    }
    doc->unlock_shared();

    doc->lock();
    if (doc->getContentId() == drawnContent) {
        doc->setPreview(std::move(crBuffer));
    }
    doc->unlock();
}

void SaveJob::addPreview(Control* control, SaveHandler& handler, uint64_t contentId) {
    updatePreview(control);
    Document* doc = control->getDocument();
    doc->lock_shared();
    if (doc->getContentId() == contentId) {
        handler.setPreview(doc->getPreview().get());
    }
    doc->unlock_shared();
}

/// Whether a file exists there which is no notebook. Only a name the user has just chosen may replace such a file.
static bool holdsSomethingElse(const fs::path& target) {
    std::error_code ec;
    const auto size = fs::file_size(target, ec);  // Fails if there is no file
    return !ec && size > 0 && !LoadHandler::isNotebook(target);
}

auto SaveJob::save() -> bool {
    Document* doc = this->control->getDocument();

    doc->lock_shared();
    this->documentReplaced = this->documentReplaced || doc->getContentId() != this->contentId;
    doc->unlock_shared();
    if (this->documentReplaced) {
        this->lastError = _("Not saved: another document has been opened meanwhile.");
        return false;
    }
    if (!this->saveAs && holdsSomethingElse(this->target)) {
        this->lastError = FS(_F("The file \"{1}\" is not a notebook, so it is not replaced. Use \"Save As\" to choose "
                                "where to save.") %
                             Util::toDisplayName(this->target.filename()));
        return false;
    }
    addPreview(this->control, this->handler, this->contentId);

    const fs::path tempTarget = Util::siblingFile(this->target, "", ".tmp");
    const fs::path backupPath = this->createBackup ? Util::siblingFile(this->target, "", "~") : fs::path{};
    if (const auto error = this->handler.saveAndReplace(tempTarget, backupPath, this->control); !error.empty()) {
        this->lastError = FS(_F("Save file error: {1}") % error);
        if (!control->getWindow()) {
            g_error("%s", this->lastError.c_str());
        }
        return false;
    }

    doc->lock();
    // The file holds what was asked for. Another document may be open by now: that one is left alone
    this->documentReplaced = doc->getContentId() != this->contentId;
    if (!this->documentReplaced) {
        this->handler.updateDocumentInfo(doc);
        doc->setFilepath(this->target);
        if (!this->createBackup) {
            doc->setCreateBackupOnSave(true);
        }
    }
    doc->unlock();

    return true;
}
