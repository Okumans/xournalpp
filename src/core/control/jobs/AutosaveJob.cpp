#include "AutosaveJob.h"

#include <glib.h>  // for g_message, g_warning

#include "control/files/Autosave.h"       // for Autosave
#include "control/jobs/Job.h"             // for JOB_TYPE_AUTOSAVE, JobType
#include "model/Document.h"               // for Document
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/PathUtil.h"                // for siblingFile
#include "util/i18n.h"                    // for FS, _F

#include "filesystem.h"  // for path

AutosaveJob::AutosaveJob(Autosave& autosave): autosave(&autosave), alive(autosave.getAliveToken()) {
    Document* doc = &autosave.getDocument();

    doc->lock_shared();
    this->work.document = doc->getFilepath();
    this->work.autosave = autosave.chooseAutosaveFile(this->work.document);
    this->contentId = doc->getContentId();

    this->handler.prepareSave(doc, this->work.autosave);
    this->writtenState = autosave.getUndoRedoHandler().captureState();
    doc->unlock_shared();
}

AutosaveJob::~AutosaveJob() = default;

bool AutosaveJob::isAfterRunWanted() const { return this->alive.isAlive(); }

void AutosaveJob::afterRun() {
    if (this->error.empty()) {
        // Only now: after a failure the same state is written again at the next autosave
        autosave->autosaveFinished(this->contentId, this->writtenState);
        return;
    }
    autosave->autosaveFailed(this->error, this->writtenState);
}

void AutosaveJob::run() {
    Document* doc = &autosave->getDocument();

    doc->lock_shared();
    const bool documentReplaced = doc->getContentId() != this->contentId;
    doc->unlock_shared();
    if (documentReplaced) {
        callAfterRun();
        return;  // It was saved or discarded before it was closed
    }

    const auto& filepath = this->work.autosave;
    g_message("%s", FS(_F("Autosaving to {1}") % filepath.string()).c_str());

    autosave->announceAutosave(this->work);
    this->error =
            handler.saveAndReplace(Util::siblingFile(filepath, "", "~"), Util::siblingFile(filepath, "", ".swap"));

    // Cache any newly pruned PDF bytes on Document without mutating live BackgroundImage state.
    handler.updatePrunedPdfCache(doc);

    if (this->error.empty()) {
        autosave->setLastAutosaveFile(this->work, this->contentId);
    }
    callAfterRun();
}

auto AutosaveJob::getType() -> JobType { return JOB_TYPE_AUTOSAVE; }
