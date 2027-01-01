/*
 * Xournal++
 *
 * Makes a new document, or opens a file. What can be opened is in the registry of import formats.
 *
 * A file is read first. Only when its notebook is ready, the user is asked about unsaved changes of the open one: a
 * file which cannot be read costs no question, and whatever goes wrong or is cancelled leaves the open notebook as it
 * is.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "control/importformat/ImportFormat.h"  // for ImportFormat, ImportResult
#include "util/raii/AliveFlag.h"                // for AliveFlag

#include "filesystem.h"  // for path

class Document;
class DocumentCloser;
class DocumentReplacer;
class FileDialogs;

namespace xoj::importing {
class ImportFormatRegistry;
class NotebookImport;
}  // namespace xoj::importing

class DocumentOpener final {
public:
    struct Host {
        std::function<void(bool busy)> setBusy;
        /// This file is going to be read. Empty: a new document
        std::function<void(const fs::path&)> opening;
        /// This notebook is the document now. Not for restored work, nor for what was made from another file
        std::function<void(const fs::path&)> opened;
        /// Shows the plugins, which may open more files. Empty: there are no plugins
        std::function<void()> showPlugins;
    };

    /// @param notebooks one of the formats: for restored work, and for files whose name has no extension
    DocumentOpener(const xoj::importing::ImportFormatRegistry& formats,
                   std::shared_ptr<xoj::importing::NotebookImport> notebooks, DocumentCloser& closer,
                   DocumentReplacer& replacer, FileDialogs& dialogs, Host host);
    ~DocumentOpener();

    /// Asymchronously closes the current document and replaces it by a new file
    void newFile();

    /// Shows an open file dialog and opens the selected file, as openFile()
    void askToOpenFile();
    /**
     * @brief Asynchronously reads the file, closes the open document and puts the new one in its place. Calls callback
     * afterwards, with boolean parameter true on success. Leaves the open document as it is in case of failure or if
     * the user cancels at any point. Waits while a job holds the document.
     * @param forceOpen Discards unsaved changes without a question, if the file can be read
     */
    void openFile(
            fs::path filepath, std::function<void(bool)> callback = [](bool) {}, int scrollToPage = -1,
            bool forceOpen = false);
    /// Shows an open file dialog for PDFs and opens the selected file, also if there is a notebook beside it
    void askToAnnotatePdf();

    /**
     * (Potentially asynchronously) Opens the given file without saving any previously opened Document. Calls callback
     * afterwards, with boolean parameter true if success. If it fails, the open document stays. WARNING: may lead to
     * data loss if the current Document has not been saved yet.
     *
     * If there is no document and the file takes its time, an empty one is shown meanwhile, and the callback gets false
     * at once.
     *
     * @param attachToDocument opens a PDF also if there is a notebook beside it
     */
    void openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                 std::function<void(bool)> callback);

    /**
     * Opens an emergency save or an autosave. WARNING: Be sure the active document has been saved (or discarded)
     * before.
     *
     * @param document the path of the document it was made of. May be empty
     */
    void openRestoredWork(fs::path filepath, fs::path document, std::function<void(bool)> callback);

    /// What is being read takes too long, or something else has come: the open notebook stays. Nothing happens if
    /// nothing is being read.
    void cancelImport();
    /// The file which is being read. Empty: none
    fs::path getImportedFile() const;

    /// Whether a file which is dropped on the window is opened. Else it is tried as a picture for the page
    bool isOpenedByADrop(const fs::path& filepath) const;
    /// Whether the name has an extension which no format takes, and the file is no notebook all the same
    bool hasUnknownExtension(const fs::path& filepath) const;
    /// Says that files with this extension are not known, and where more formats may come from
    void showUnknownExtension(const fs::path& filepath);

private:
    /// A file on its way to the window
    struct Opening {
        fs::path file;  ///< As asked for
        std::function<void(bool)> callback;
        int scrollToPage = -1;
        bool inPlaceOfItsNotebook = false;  ///< Opens a PDF also if there is a notebook beside it
        bool askAboutChanges = true;
        bool forceClose = false;
        std::shared_ptr<xoj::importing::ImportFormat> format;  ///< Decided by the extension if there is none yet

        std::shared_ptr<xoj::importing::ImportFormat> reader;  ///< `format`, or the one of the notebook beside the file
        fs::path read;                                         ///< `file`, or the notebook beside it
        /// Of an emergency save or an autosave: the path of the document it was made of
        std::optional<fs::path> restoredDocument;
    };

    /// When no job holds the document
    void openWhenFree(std::shared_ptr<Opening> opening);
    /// Decides who reads the file
    void open(const std::shared_ptr<Opening>& opening);
    void askForFormat(const std::shared_ptr<Opening>& opening,
                      std::vector<std::shared_ptr<xoj::importing::ImportFormat>> formats);
    void read(const std::shared_ptr<Opening>& opening);
    /// Something has to come first: a question, or the end of a long import
    void showWhileWaiting(Opening& opening);
    void finishReading(const std::shared_ptr<Opening>& opening, xoj::importing::ImportResult result);
    void closeAndReplace(const std::shared_ptr<Opening>& opening, xoj::importing::ImportedNotebook notebook);
    void replace(const std::shared_ptr<Opening>& opening, xoj::importing::ImportedNotebook notebook);
    void finish(const std::shared_ptr<Opening>& opening, bool opened);

    /// The notebook beside the file, if that is what is opened
    fs::path getFileToRead(const Opening& opening) const;
    /// Something was saved since the file was read, perhaps this very file
    bool isOutdated(const Opening& opening, const Document& doc) const;
    void showFailure(const Opening& opening, const xoj::importing::ImportFailure& failure);
    void replaceByNewDocument();

    const xoj::importing::ImportFormatRegistry* formats;
    std::shared_ptr<xoj::importing::NotebookImport> notebooks;
    DocumentCloser* closer;
    DocumentReplacer* replacer;
    FileDialogs* dialogs;
    Host host;
    /// Is being read
    std::shared_ptr<Opening> reading;
    xoj::util::AliveFlag aliveFlag;
};
