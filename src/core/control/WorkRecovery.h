/*
 * Xournal++
 *
 * Offers the work which a crashed or killed program left behind: its emergency save and its autosaves
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "AutosaveRecord.h"  // for AutosaveRecord
#include "filesystem.h"      // for path, file_time_type

class Autosave;
class DocumentCloser;
class DocumentOpener;
class FileDialogs;

/// A document which was read from a file the program wrote for itself, not from the user's own
struct RestoredWork {
    /// The copies of the work, the one to read first. They are deleted once it is safe elsewhere, or discarded.
    std::vector<fs::path> files;
    /// Where the document is to be saved. Empty if the user has to choose.
    fs::path document;
    /// The record which names one of the files. No other program offers it as long as it is held here.
    std::optional<AutosaveRecord> record;

    /// Deletes the copies, except the one at `keep`. @return An error message for the user, or an empty string
    std::string discard(const fs::path& keep = {});
};

class WorkRecovery final {
public:
    /// An autosave which can be restored
    struct Leftover {
        AutosaveRecord record;
        fs::file_time_type written;
        /// The document was saved after the autosave was written
        bool documentIsNewer;
    };

    WorkRecovery(DocumentCloser& closer, DocumentOpener& opener, Autosave& autosave, FileDialogs& dialogs,
                 std::function<bool()> hasWindow, fs::path recordFolder);

    /**
     * At the start of the program: asks about the emergency save, then about the autosaves, the newest one first. Once
     * something is restored the other questions wait for the next start, as the window holds one document. Waits while
     * a file is on its way to the window, which may have a question of its own.
     */
    void offerAll();
    /// Asks about the autosaves of this document that are newer than it. Does nothing before offerAll() was called.
    void offerFor(const fs::path& document);

    /**
     * Opens what a crashed or killed program left behind, as an unsaved document. Asks before the open document is
     * closed. If the user keeps that one, or something else is opened meanwhile, `callback` is not called: the work is
     * offered again at the next start.
     * @param callback Gets nullptr, or the work if it could not be loaded: the open document stays then
     */
    void restoreWork(RestoredWork work, std::function<void(RestoredWork* failed)> callback);

    /**
     * The autosaves among `records` that are there, the newest one first. Forgets those which are gone, but not those
     * whose folder is gone: that may be a drive which is not connected.
     */
    static std::deque<Leftover> findAutosaves(std::vector<AutosaveRecord> records);

private:
    void offerEmergencySave(const fs::path& file, std::vector<AutosaveRecord> records);
    void offerAutosaves(std::vector<AutosaveRecord> records);
    void askAboutNext(std::deque<Leftover> leftovers);
    void offerAllNow();
    void askAboutNextNow(std::deque<Leftover> leftovers);

    DocumentCloser* closer;
    DocumentOpener* opener;
    Autosave* autosave;
    FileDialogs* dialogs;
    std::function<bool()> hasWindow;
    fs::path recordFolder;
    bool started = false;
    xoj::util::AliveFlag aliveFlag;
};
