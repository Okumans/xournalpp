#include "SaveJob.h"

#include <algorithm>     // for max
#include <chrono>        // for duration_cast, seconds
#include <memory>        // for __shared_ptr_access
#include <optional>      // for optional
#include <shared_mutex>  // for shared_lock
#include <system_error>  // for error_code
#include <vector>        // for vector

#include <adwaita.h>  // for ADW_RESPONSE_DESTRUCTIVE, ADW_RESPONSE_SUGGESTED
#include <cairo.h>    // for cairo_create, cairo_destroy
#include <glib.h>     // for g_warning, g_error, g_date_time_*

#include "control/Control.h"                // for Control
#include "control/PdfCache.h"               // for PdfCache
#include "control/PdfPageDrawing.h"         // for drawWithPdf
#include "control/files/DocumentCloser.h"   // for DocumentCloser
#include "control/files/DocumentSaver.h"    // for DocumentSaver
#include "control/jobs/BlockingJob.h"       // for BlockingJob
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "control/xojfile/LoadHandler.h"    // for LoadHandler
#include "model/Document.h"                 // for Document
#include "model/DocumentWrite.h"            // for DocumentWrite
#include "model/PageRef.h"                  // for PageRef
#include "model/PageType.h"                 // for PageType
#include "model/XojPage.h"                  // for XojPage
#include "util/PathUtil.h"                  // for siblingFile, toDisplayName
#include "util/XojMsgBox.h"                 // for XojMsgBox
#include "util/i18n.h"                      // for FS, _, _F
#include "util/raii/CStringWrapper.h"       // for OwnedCString
#include "util/raii/CairoWrappers.h"        // for CairoSurfaceSPtr, CairoSPtr
#include "view/DocumentView.h"              // for DocumentView
#include "view/PdfPart.h"                   // for PdfPart, PdfPartRequest

#include "filesystem.h"  // for path

namespace {
std::string formatLocalTime(fs::file_time_type time) {
    const auto age = std::chrono::duration_cast<std::chrono::seconds>(fs::file_time_type::clock::now() - time);
    GDateTime* now = g_date_time_new_now_local();
    GDateTime* then = g_date_time_add_seconds(now, -static_cast<double>(age.count()));
    auto text = xoj::util::OwnedCString::assumeOwnership(then ? g_date_time_format(then, "%x %X") : nullptr);
    if (then) {
        g_date_time_unref(then);
    }
    g_date_time_unref(now);
    return text ? text.get() : "";
}

/**
 * Where the version of another program is kept when the user overwrites it: "<name> (replaced).xopp". Not
 * "<name>.xopp~", which every save writes and deletes again: this one is there until the user deletes it.
 */
fs::path nameForReplacedVersion(const fs::path& target) {
    const auto extension = target.extension().u8string();
    for (size_t n = 1;; ++n) {
        const std::string suffix = (n == 1 ? " (replaced)" : " (replaced " + std::to_string(n) + ")") +
                                   std::string(extension.begin(), extension.end());
        const fs::path path = Util::siblingFile(target.parent_path() / target.stem(), "", suffix);
        std::error_code ec;
        if (!fs::exists(path, ec)) {
            return path;
        }
    }
}
}  // namespace


SaveJob::SaveJob(Control* control, std::function<void(bool)> callback, std::optional<fs::path> saveAs,
                 std::optional<uint64_t> contentId, std::optional<OverwriteOptions> overwrite):
        BlockingJob(control, _("Save")), saveAs(std::move(saveAs)), callback(std::move(callback)) {
    Document* doc = control->getDocument();
    doc->lock_shared();
    this->contentId = contentId.value_or(doc->getContentId());
    this->documentReplaced = doc->getContentId() != this->contentId;
    if (!this->documentReplaced) {
        this->target = this->saveAs.value_or(doc->getFilepath());
        if (this->saveAs) {
            // No need to back up or re-confirm what was at a newly chosen name
            this->createBackup = false;
            this->retainBackup = false;
        } else if (overwrite) {
            // Always keep the external version regardless of session backup settings
            this->createBackup = true;
            this->retainBackup = true;
            this->expectedFingerprint = overwrite->agreedDiskFingerprint;
        } else {
            this->createBackup = doc->shouldCreateBackupOnSave();
            this->retainBackup = false;
            this->expectedFingerprint = doc->getDiskFingerprint();
        }
        if (control->getExports().isWriting(this->target)) {
            this->refusal = FS(_F("An export is still writing \"{1}\". Save under another name, or once it is done.") %
                               Util::toDisplayName(this->target.filename()));
        }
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
    if (this->externalChange) {
        this->control->getDocumentCloser().cancelWaitingCloses();
        Document* doc = this->control->getDocument();
        doc->lock_shared();
        const bool replaced = this->documentReplaced || doc->getContentId() != this->contentId;
        doc->unlock_shared();
        if (replaced) {
            this->callback(false);
            return;
        }
        askAboutExternalChange();
        return;
    }
    if (!this->lastError.empty()) {
        this->control->getDocumentCloser().cancelWaitingCloses();
        XojMsgBox::showErrorToUser(control->getGtkWindow(), this->lastError);
        callback(false);
    } else if (this->documentReplaced) {
        callback(false);
    } else {
        this->control->getDocumentSaver().resetSavedStatus(this->savedState);
        if (const auto& warning = this->handler.getWarningMessage(); !warning.empty()) {
            XojMsgBox::showMessageToUser(control->getGtkWindow(), warning, GTK_MESSAGE_WARNING);
        }
        callback(true);
    }
}

void SaveJob::askAboutExternalChange() {
    const fs::path backupName = nameForReplacedVersion(this->target).filename();
    const std::string body =
            FS(_F("File: {1}\n"
                  "Your version: {2}\n"
                  "Version on disk: {3}\n\n"
                  "Save under a new name to keep both versions, or overwrite the file on disk (the "
                  "version on disk will be kept as \"{4}\").") %
               Util::toDisplayName(this->target.filename()) % formatLocalTime(this->externalChange->knownMtime) %
               formatLocalTime(this->externalChange->diskMtime) % Util::toDisplayName(backupName));

    enum { OVERWRITE = 1, SAVE_AS };
    std::vector<XojMsgBox::Button> buttons = {
            {_("Cancel"), GTK_RESPONSE_CANCEL},
            {_("Overwrite"), OVERWRITE, ADW_RESPONSE_DESTRUCTIVE},
            {_("Save As…"), SAVE_AS, ADW_RESPONSE_SUGGESTED},
    };

    Control* ctrl = this->control;
    auto cb = std::move(this->callback);
    const uint64_t cid = this->contentId;
    auto diskFingerprint = this->externalChange->diskFingerprint;

    XojMsgBox::askQuestion(
            ctrl->getGtkWindow(), _("The file was changed by another program"), body, buttons,
            ctrl->getAliveToken().bind([ctrl, cb = std::move(cb), cid,
                                        diskFingerprint = std::move(diskFingerprint)](int response) mutable {
                Document* doc = ctrl->getDocument();
                doc->lock_shared();
                const bool replaced = doc->getContentId() != cid;
                doc->unlock_shared();
                if (replaced) {
                    cb(false);
                    return;
                }
                if (response == SAVE_AS) {
                    ctrl->getDocumentSaver().saveAs(std::move(cb));
                } else if (response == OVERWRITE) {
                    ctrl->settleForSaving();
                    auto* job = new SaveJob(ctrl, std::move(cb), std::nullopt, cid,
                                            OverwriteOptions{std::move(diskFingerprint)});
                    ctrl->getScheduler()->addJob(job, JOB_PRIORITY_URGENT);
                    job->unref();
                } else {
                    cb(false);
                }
            }),
            SAVE_AS);
}

auto SaveJob::drawPreview(const Document& doc, uint64_t* contentId) -> xoj::util::CairoSurfaceSPtr {
    const int previewSize = 128;

    xoj::util::CairoSurfaceSPtr crBuffer;

    std::shared_ptr<PdfCache> cache;
    {
        std::shared_lock lock(doc);
        cache = std::make_shared<PdfCache>(doc.getPdfDocument(), nullptr);
    }
    cache->setMinimumRenderZoom(0.01);  // As small as the picture
    xoj::util::CairoSPtr cr;
    // Makes the picture anew: the page may have got another size while the PDF was rendered
    const auto preparePicture = [&](const XojPage& page) {
        const double zoom = previewSize / std::max(page.getWidth(), page.getHeight());
        crBuffer.reset(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, ceil_cast<int>(page.getWidth() * zoom),
                                                  ceil_cast<int>(page.getHeight() * zoom)),
                       xoj::util::adopt);
        cr.reset(cairo_create(crBuffer.get()), xoj::util::adopt);
        cairo_scale(cr.get(), zoom, zoom);
    };
    xoj::view::PdfPart pdf;
    const bool finished = xoj::drawWithPdf(
            doc, cache, pdf,
            [&]() -> std::optional<xoj::view::PdfPartRequest> {
                if (doc.getPageCount() == 0) {
                    return std::nullopt;
                }
                preparePicture(*doc.getPage(0));
                return xoj::view::PdfPartRequest::of(*doc.getPage(0), cr.get());
            },
            [&] {
                if (contentId) {
                    *contentId = doc.getContentId();
                }
                if (doc.getPageCount() == 0) {
                    return;
                }
                const PageRef page = doc.getPage(0);
                xoj::view::BackgroundFlags flags = xoj::view::backgroundWithPdf(pdf);
                if (!page->getBackgroundType().isPdfPage()) {
                    flags.forceBackgroundColor = xoj::view::FORCE_AT_LEAST_BACKGROUND_COLOR;
                }
                DocumentView view;
                view.drawPage(page, cr.get(), true /* don't render erasable */, flags);
            });
    return finished ? std::move(crBuffer) : xoj::util::CairoSurfaceSPtr();
}

void SaveJob::updatePreview(Control* control) {
    Document* doc = control->getDocument();
    uint64_t drawnContent = 0;
    auto picture = drawPreview(*doc, &drawnContent);
    const DocumentWrite write(*doc);
    if (doc->getContentId() == drawnContent) {
        doc->setPreview(std::move(picture));
    }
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

auto SaveJob::detectExternalChange() -> bool {
    if (this->saveAs || !this->expectedFingerprint) {
        return false;
    }
    const auto cmp = this->expectedFingerprint->compare(this->target);
    // An empty (0-byte) or deleted file holds nothing to lose
    if (cmp.match == Util::FileFingerprint::Match::Changed && cmp.diskSize > 0) {
        this->externalChange = ExternalChange{this->expectedFingerprint->mtime, cmp.diskMtime,
                                              Util::FileFingerprint::read(this->target)};
        return true;
    }
    return false;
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
    if (!this->refusal.empty()) {
        this->lastError = this->refusal;
        return false;
    }
    if (!this->saveAs && holdsSomethingElse(this->target)) {
        this->lastError = FS(_F("The file \"{1}\" is not a notebook, so it is not replaced. Use \"Save As\" to choose "
                                "where to save.") %
                             Util::toDisplayName(this->target.filename()));
        return false;
    }
    if (detectExternalChange()) {
        return false;
    }
    addPreview(this->control, this->handler, this->contentId);

    const fs::path tempTarget = Util::siblingFile(this->target, "", ".tmp");
    const fs::path backupPath = this->retainBackup ? nameForReplacedVersion(this->target) :
                                this->createBackup ? Util::siblingFile(this->target, "", "~") :
                                                     fs::path{};
    auto beforeReplace = [this]() -> std::string { return detectExternalChange() ? "changed" : ""; };
    const auto error = this->handler.saveAndReplace(tempTarget, backupPath, this->control, Util::safeRenameFile,
                                                    this->retainBackup, beforeReplace);
    if (this->externalChange) {
        return false;
    }
    if (!error.empty()) {
        this->lastError = FS(_F("Save file error: {1}") % error);
        if (!control->getWindow()) {
            g_error("%s", this->lastError.c_str());
        }
        return false;
    }

    const auto newFingerprint = Util::FileFingerprint::read(this->target);

    const DocumentWrite write(*doc);
    // The file holds what was asked for. Another document may be open by now: that one is left alone
    this->documentReplaced = doc->getContentId() != this->contentId;
    if (!this->documentReplaced) {
        this->handler.updateDocumentInfo(doc);
        doc->setFilepath(this->target);
        doc->setDiskFingerprint(newFingerprint);
        if (!this->createBackup) {
            doc->setCreateBackupOnSave(true);
        }
    }

    return true;
}
