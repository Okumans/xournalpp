#include "DocumentSaver.h"

#include <utility>  // for move

#include "control/RecentManager.h"      // for RecentManager
#include "control/settings/Settings.h"  // for Settings
#include "model/Document.h"             // for Document

#include "Autosave.h"     // for Autosave
#include "FileDialogs.h"  // for FileDialogs

DocumentSaver::DocumentSaver(Document& doc, UndoRedoHandler& undoRedo, Settings& settings, Autosave& autosave,
                             FileDialogs& dialogs, Host host):
        doc(&doc),
        undoRedo(&undoRedo),
        settings(&settings),
        autosave(&autosave),
        dialogs(&dialogs),
        host(std::move(host)) {}

void DocumentSaver::save(std::function<void(bool)> callback) { saveImpl(false, std::move(callback)); }

void DocumentSaver::saveAs(std::function<void(bool)> callback) { saveImpl(true, std::move(callback)); }

void DocumentSaver::saveImpl(bool saveAs, std::function<void(bool)> callback) {
    // clear selection before saving
    host.endEditing();

    this->doc->lock_shared();
    fs::path filepath = this->doc->getFilepath();
    // The request is for this document, also if a dialog is answered after it has been replaced
    const uint64_t contentId = this->doc->getContentId();
    this->doc->unlock_shared();

    auto doSave = [self = this, cb = callback, contentId](std::optional<fs::path> target) {
        // clear selection before saving
        self->host.endEditing();

        self->host.startJob(std::move(cb), std::move(target), contentId);
    };

    if (saveAs || filepath.empty()) {
        this->doc->lock_shared();
        auto suggestedPath = this->doc->createSaveFoldername(this->settings->getLastSavePath());
        suggestedPath /= this->doc->createSaveFilename(Document::XOPP, this->settings->getDefaultSaveName());
        this->doc->unlock_shared();
        dialogs->chooseWhereToSave(std::move(suggestedPath),
                                   aliveFlag.bind([doSave = std::move(doSave), self = this,
                                                   cb = std::move(callback)](std::optional<fs::path> p) {
                                       if (p && !p->empty()) {
                                           self->settings->setLastSavePath(p->parent_path());
                                           doSave(std::move(p));
                                       } else {
                                           cb(false);
                                       }
                                   }));
    } else {
        doSave(std::nullopt);
    }
}

void DocumentSaver::resetSavedStatus(UndoRedoHandler::StateId savedState) {
    this->doc->lock_shared();
    auto filepath = this->doc->getFilepath();
    this->doc->unlock_shared();

    this->undoRedo->documentSaved(savedState);
    this->host.noteSaved();
    this->autosave->documentSaved(filepath, savedState);
    RecentManager::addRecentFileFilename(filepath);
    this->host.updateTitle();
}
