#include "AutosaveJob.h"

#include <glib.h>  // for g_message, g_warning

#include "control/Control.h"              // for Control
#include "control/jobs/Job.h"             // for JOB_TYPE_AUTOSAVE, JobType
#include "model/Document.h"               // for Document
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/PathUtil.h"                // for siblingFile
#include "util/XojMsgBox.h"               // for XojMsgBox
#include "util/i18n.h"                    // for FS, _F

#include "filesystem.h"  // for path

AutosaveJob::AutosaveJob(Control* control): control(control), alive(control->getAliveToken()) {
    Document* doc = control->getDocument();

    doc->lock_shared();
    this->work.document = doc->getFilepath();
    this->work.autosave = control->chooseAutosaveFile(this->work.document);
    this->contentId = doc->getContentId();

    this->handler.prepareSave(doc, this->work.autosave);
    this->writtenState = control->getUndoRedoHandler()->captureState();
    doc->unlock_shared();
}

AutosaveJob::~AutosaveJob() = default;

bool AutosaveJob::isAfterRunWanted() const { return this->alive.isAlive(); }

void AutosaveJob::afterRun() {
    if (this->error.empty()) {
        // Only now: after a failure the same state is written again at the next autosave
        control->autosaveFinished(this->contentId, this->writtenState);
        return;
    }
    if (!control->shouldReportAutosaveFailure(this->writtenState)) {
        g_warning("Error while autosaving: %s", this->error.c_str());
        return;
    }
    std::string msg = FS(_F("Error while autosaving: {1}") % this->error);
    XojMsgBox::showErrorToUser(control->getGtkWindow(), msg);
}

void AutosaveJob::run() {
    Document* doc = control->getDocument();

    doc->lock_shared();
    const bool documentReplaced = doc->getContentId() != this->contentId;
    doc->unlock_shared();
    if (documentReplaced) {
        callAfterRun();
        return;  // It was saved or discarded before it was closed
    }

    const auto& filepath = this->work.autosave;
    g_message("%s", FS(_F("Autosaving to {1}") % filepath.string()).c_str());

    control->announceAutosave(this->work);
    this->error =
            handler.saveAndReplace(Util::siblingFile(filepath, "", "~"), Util::siblingFile(filepath, "", ".swap"));

    // Cache any newly pruned PDF bytes on Document without mutating live BackgroundImage state.
    handler.updatePrunedPdfCache(doc);

    if (this->error.empty()) {
        control->setLastAutosaveFile(this->work, this->contentId);
    }
    callAfterRun();
}

auto AutosaveJob::getType() -> JobType { return JOB_TYPE_AUTOSAVE; }
