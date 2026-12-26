/*
 * Xournal++
 *
 * Writes the document to a file of its own from time to time, and keeps account of the copies of unsaved work: the
 * last autosave, and what the document was restored from
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <functional>
#include <mutex>
#include <optional>
#include <string>

#include <glib.h>  // for guint

#include "control/AutosaveRecord.h"      // for AutosaveRecord
#include "control/PostponedWhileBusy.h"  // for PostponedWhileBusy
#include "control/WorkRecovery.h"        // for RestoredWork
#include "undo/UndoRedoHandler.h"        // for UndoRedoHandler
#include "util/raii/AliveFlag.h"         // for AliveFlag

#include "filesystem.h"  // for path

class Document;
class FileDialogs;
class Settings;
class XournalScheduler;

/// For the UI thread, except what is said to be called by the job
class Autosave final {
public:
    /// @param isBusy whether a gesture runs, which an autosave would stall
    Autosave(Document& doc, UndoRedoHandler& undoRedo, const Settings& settings, XournalScheduler& scheduler,
             FileDialogs& dialogs, std::function<bool()> isBusy, fs::path recordFolder);
    ~Autosave();

    void enableAutosave(bool enable);
    /// The autosave timer has fired: saves now, or once the gesture running on the canvas is over
    void autosaveDue();

    /// The document was written to its file `savedTo`, as it was in `savedState`: the copies are not needed any more
    void documentSaved(const fs::path& savedTo, UndoRedoHandler::StateId savedState);
    /// The document is closed: it was saved, or the user does not want it
    void documentClosed();

    /// The document that is open now was read from `work`: it is unsaved, and `work` stays until it is saved
    void finishRestore(RestoredWork work);
    /// Whether the user chose to close the document without saving it: documentClosed() then deletes what it was
    /// restored from, instead of leaving it to be offered again
    void setRestoredWorkDiscarded(bool discarded) { restoredWorkDiscarded = discarded; }

    /// From here on, nothing is offered after a crash until the next autosave
    void deleteLastAutosaveFile();

public:
    // For AutosaveJob
    Document& getDocument() const { return *doc; }
    UndoRedoHandler& getUndoRedoHandler() const { return *undoRedo; }
    [[nodiscard]] xoj::util::AliveToken getAliveToken() const noexcept { return aliveFlag.token(); }

    /// Where to autosave `document`: over its last autosave, else to a new file, as others may have been left behind
    fs::path chooseAutosaveFile(const fs::path& document);
    /// An autosave is about to be written. From here on it is found if the program is killed. In the job's thread.
    void announceAutosave(const AutosaveRecord::Work& work);
    /// The autosave is written: deletes the last one if it is another file. In the job's thread.
    void setLastAutosaveFile(const AutosaveRecord::Work& work, uint64_t contentId);
    /// The UI thread hears of the autosave. `contentId` and `state` are those of the document it was made of.
    void autosaveFinished(uint64_t contentId, UndoRedoHandler::StateId state);
    /// The UI thread hears that autosaving `state` failed
    void autosaveFailed(const std::string& error, UndoRedoHandler::StateId state);

private:
    static bool autosaveCallback(Autosave* self);
    void startAutosave();
    void deleteAutosaveFile(const fs::path& file);
    /// Tells the crash handler which autosave belongs to the open document
    void updateEmergencyRecord();
    /// Whether to tell the user that autosaving `state` failed: once per state, as autosave keeps trying
    bool shouldReportAutosaveFailure(UndoRedoHandler::StateId state);

    /// The restored document is on disk elsewhere (at `savedTo`, or in an autosave), or was discarded
    void removeRestoredWork(const fs::path& savedTo = {});
    /// Another document is open. The files stay, to be offered again
    void releaseRestoredWork();

    Document* doc;
    UndoRedoHandler* undoRedo;
    const Settings* settings;
    XournalScheduler* scheduler;
    FileDialogs* dialogs;

    /**
     * The autosave handler ID
     */
    guint autosaveTimeout = 0;
    /// An autosave does not stall a running gesture
    PostponedWhileBusy postponedAutosave;
    std::mutex autosaveFileMutex;   ///< Protects the following ones
    AutosaveRecord autosaveRecord;  ///< Names the last autosave
    uint64_t autosavedContent = 0;  ///< The document it was made of
    bool autosaveIsNews = false;    ///< It was written, but autosaveFinished() was not called yet
    std::string restoredRecordId;   ///< Of the record in restoredWork

    std::optional<UndoRedoHandler::StateId> reportedAutosaveFailure;

    /// What the current document was restored from, as long as it is not saved: the only copy on disk
    std::optional<RestoredWork> restoredWork;
    /// The user chose to close the document without saving it
    bool restoredWorkDiscarded = false;

    xoj::util::AliveFlag aliveFlag;
};
