/*
 * Xournal++
 *
 * Saves the document, and asks where to if it has no file yet
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <functional>
#include <optional>

#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler
#include "util/raii/AliveFlag.h"   // for AliveFlag

#include "filesystem.h"  // for path

class Autosave;
class Document;
class FileDialogs;
class Settings;

class DocumentSaver final {
public:
    struct Host {
        /// Gives the document what is held outside of it: gestures, the selection, the text being typed
        std::function<void()> endEditing;
        /// Starts a SaveJob, see there for the parameters
        std::function<void(std::function<void(bool)> callback, std::optional<fs::path> saveAs, uint64_t contentId)>
                startJob;
        /// For those who want to know of every save
        std::function<void()> noteSaved;
        /// For the list of the recent files
        std::function<void(const fs::path& file)> addRecentFile;
        std::function<void()> updateTitle;
    };

    DocumentSaver(Document& doc, UndoRedoHandler& undoRedo, Settings& settings, Autosave& autosave,
                  FileDialogs& dialogs, Host host);

    /**
     * @brief Asynchronously saves the document and calls callback afterwards with boolean parameter true on success.
     * May ask the user for a place to save if necessary.
     */
    void save(std::function<void(bool)> callback = [](bool) {});
    /**
     * @brief Asks the user for a new location, asynchronously saves the document there and calls callback afterwards.
     */
    void saveAs(std::function<void(bool)> callback = [](bool) {});

    /// The document was written to its file, as it was in `savedState`
    void resetSavedStatus(UndoRedoHandler::StateId savedState);

private:
    void saveImpl(bool saveAs, std::function<void(bool)> callback);

    Document* doc;
    UndoRedoHandler* undoRedo;
    Settings* settings;
    Autosave* autosave;
    FileDialogs* dialogs;
    Host host;
    xoj::util::AliveFlag aliveFlag;
};
