#include "Autosave.h"

#include <memory>        // for make_unique
#include <system_error>  // for error_code
#include <utility>       // for move

#include "control/CrashHandler.h"           // for setEmergencyRecord
#include "control/jobs/AutosaveJob.h"       // for AutosaveJob
#include "control/jobs/Scheduler.h"         // for JOB_PRIORITY_NONE
#include "control/jobs/XournalScheduler.h"  // for XournalScheduler
#include "control/settings/Settings.h"      // for Settings
#include "model/Document.h"                 // for Document
#include "model/DocumentWrite.h"            // for DocumentWrite
#include "undo/EmergencySaveRestore.h"      // for EmergencySaveRestore
#include "util/PathUtil.h"                  // for siblingFile, toDisplayName, clearExtensions
#include "util/glib_casts.h"                // for wrap_v
#include "util/i18n.h"                      // for FS, _F

#include "FileDialogs.h"  // for FileDialogs

Autosave::Autosave(Document& doc, UndoRedoHandler& undoRedo, const Settings& settings, XournalScheduler& scheduler,
                   FileDialogs& dialogs, std::function<bool()> isBusy, fs::path recordFolder):
        doc(&doc),
        undoRedo(&undoRedo),
        settings(&settings),
        scheduler(&scheduler),
        dialogs(&dialogs),
        postponedAutosave(std::move(isBusy), [this] { startAutosave(); }),
        autosaveRecord(std::move(recordFolder)) {}

Autosave::~Autosave() { enableAutosave(false); }

auto Autosave::chooseAutosaveFile(const fs::path& document) -> fs::path {
    {
        std::lock_guard lock(this->autosaveFileMutex);
        if (const auto& last = this->autosaveRecord.getWork(); last && last->document == document) {
            return last->autosave;
        }
    }
    fs::path base = document.empty() ? Util::getAutosaveFilepath() : document;
    Util::clearExtensions(base);
    // What is there already is not ours: left behind by a killed program, or of another one which is running
    for (int i = 1;; ++i) {
        const auto suffix = i == 1 ? std::string(".autosave.xopp") : ".autosave-" + std::to_string(i) + ".xopp";
        auto file = Util::siblingFile(base, document.empty() ? "" : ".", suffix);
        if (std::error_code ec; !fs::exists(file, ec)) {
            return file;
        }
    }
}

void Autosave::announceAutosave(const AutosaveRecord::Work& work) {
    std::lock_guard lock(this->autosaveFileMutex);
    if (!this->autosaveRecord.getWork()) {
        this->autosaveRecord.write(work);
        updateEmergencyRecord();
    }
    // Else the last autosave stays the one to restore until this one is complete
}

void Autosave::setLastAutosaveFile(const AutosaveRecord::Work& work, uint64_t contentId) {
    std::lock_guard lock(this->autosaveFileMutex);
    const auto last = this->autosaveRecord.getWork();
    if (last != work || !this->autosaveRecord.isStored()) {
        this->autosaveRecord.write(work);
        updateEmergencyRecord();
    }
    if (last && last->autosave != work.autosave) {
        deleteAutosaveFile(last->autosave);
    }
    this->autosavedContent = contentId;
    this->autosaveIsNews = true;
}

void Autosave::autosaveFinished(uint64_t contentId, UndoRedoHandler::StateId state) {
    bool isStored = false;
    {
        std::lock_guard lock(this->autosaveFileMutex);
        if (!this->autosaveIsNews || this->autosavedContent != contentId) {
            return;  // It is deleted already
        }
        this->autosaveIsNews = false;
        isStored = this->autosaveRecord.isStored();
    }
    this->doc->lock_shared();
    const bool documentReplaced = this->doc->getContentId() != contentId;
    this->doc->unlock_shared();
    if (documentReplaced) {
        deleteLastAutosaveFile();
        return;
    }
    if (!this->undoRedo->isChanged()) {
        // Saved in the meantime, or everything was undone
        deleteLastAutosaveFile();
        this->undoRedo->documentAutosaved(this->undoRedo->captureState());
        return;
    }
    this->undoRedo->documentAutosaved(state);
    if (isStored) {
        removeRestoredWork();
    }
}

void Autosave::deleteLastAutosaveFile() {
    std::lock_guard lock(this->autosaveFileMutex);
    if (const auto last = this->autosaveRecord.getWork()) {
        deleteAutosaveFile(last->autosave);
    }
    // Also if the file could not be deleted: it is not wanted anymore
    this->autosaveRecord.clear();
    this->autosaveIsNews = false;
    updateEmergencyRecord();
}

void Autosave::deleteAutosaveFile(const fs::path& file) {
    std::error_code ec;
    if (!fs::remove(file, ec) && ec) {
        auto msg = FS(_F("Could not remove old autosave file \"{1}\": {2}") % Util::toDisplayName(file) % ec.message());
        aliveFlag.post([msg, this]() { dialogs->showError(msg); });
    }
}

void Autosave::updateEmergencyRecord() {
    const auto& own = this->autosaveRecord.getId();
    setEmergencyRecord(own.empty() ? this->restoredRecordId : own);
}

void Autosave::finishRestore(RestoredWork work) {
    {
        const DocumentWrite write(*this->doc);
        this->doc->setFilepath(work.document);
    }

    // Marks the document as changed
    this->undoRedo->addUndoAction(std::make_unique<EmergencySaveRestore>());

    // The files stay until the document is saved, autosaved or discarded: before that, a power cut would lose it
    {
        std::lock_guard lock(this->autosaveFileMutex);
        this->restoredRecordId = work.record ? work.record->getId() : "";
        updateEmergencyRecord();
    }
    this->restoredWork = std::move(work);
    this->restoredWorkDiscarded = false;
}

void Autosave::removeRestoredWork(const fs::path& savedTo) {
    if (!this->restoredWork) {
        return;
    }
    const auto error = this->restoredWork->discard(savedTo);
    releaseRestoredWork();
    if (!error.empty()) {
        dialogs->showError(error);
    }
}

void Autosave::documentSaved(const fs::path& savedTo, UndoRedoHandler::StateId savedState) {
    removeRestoredWork(savedTo);

    bool autosavedSince = false;
    {
        // An autosave the UI thread has not heard of yet was written after this save
        std::lock_guard lock(this->autosaveFileMutex);
        autosavedSince = this->autosaveIsNews;
    }
    if (!autosavedSince || !this->undoRedo->isChanged()) {
        deleteLastAutosaveFile();
        // Going back to what was autosaved, but not saved, needs a new autosave
        this->undoRedo->documentAutosaved(savedState);
    }
}

void Autosave::documentClosed() {
    if (this->restoredWorkDiscarded) {
        removeRestoredWork();
    }
    releaseRestoredWork();
    deleteLastAutosaveFile();  // The document was saved, or the user does not want it
}

void Autosave::releaseRestoredWork() {
    this->restoredWork.reset();
    this->restoredWorkDiscarded = false;
    std::lock_guard lock(this->autosaveFileMutex);
    this->restoredRecordId.clear();
    updateEmergencyRecord();
}

auto Autosave::autosaveCallback(Autosave* self) -> bool {
    self->autosaveDue();
    return true;
}

void Autosave::autosaveDue() { this->postponedAutosave.request(); }

void Autosave::startAutosave() {
    if (!this->undoRedo->isChangedAutosave()) {
        // do nothing, nothing changed
        return;
    }

    auto* job = new AutosaveJob(*this);
    this->scheduler->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
}

void Autosave::enableAutosave(bool enable) {
    if (this->autosaveTimeout) {
        g_source_remove(this->autosaveTimeout);
        this->autosaveTimeout = 0;
    }
    if (!enable) {
        this->postponedAutosave.cancel();
    }

    if (enable) {
        auto timeout = guint(settings->getAutosaveTimeout()) * 60U;
        this->autosaveTimeout = g_timeout_add_seconds(timeout, xoj::util::wrap_v<autosaveCallback>, this);
    }
}

void Autosave::autosaveFailed(const std::string& error, UndoRedoHandler::StateId state) {
    if (!shouldReportAutosaveFailure(state)) {
        g_warning("Error while autosaving: %s", error.c_str());
        return;
    }
    std::string msg = FS(_F("Error while autosaving: {1}") % error);
    dialogs->showError(msg);
}

auto Autosave::shouldReportAutosaveFailure(UndoRedoHandler::StateId state) -> bool {
    if (this->reportedAutosaveFailure == state) {
        return false;
    }
    this->reportedAutosaveFailure = state;
    return true;
}
