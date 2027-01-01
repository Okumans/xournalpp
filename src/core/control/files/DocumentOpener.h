/*
 * Xournal++
 *
 * Makes a new document, or opens a file. What can be opened is in the registry of import formats.
 *
 * A file is read first. Only when its notebook is ready, the user is asked about unsaved changes of the open one: a
 * file which cannot be read costs no question, and whatever goes wrong or is cancelled leaves the open notebook as it
 * is.
 *
 * One file at a time is on its way: the newest one which was asked for. What was asked for before gets false.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "control/importformat/ImportFormat.h"  // for ImportFormat, ImportResult
#include "util/raii/AliveFlag.h"                // for AliveFlag

#include "filesystem.h"  // for path

class DocumentCloser;
class DocumentReplacer;
class FileDialogs;

namespace xoj::importing {
class ImportFormatRegistry;
class NotebookImport;
}  // namespace xoj::importing

class DocumentOpener final {
public:
    enum class Outcome {
        OPENED,
        FAILED,    ///< It cannot be opened, and the user knows
        CANCELLED  ///< By the user, or something else has come
    };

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
    DocumentOpener(xoj::importing::ImportFormatRegistry& formats,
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
    void openRestoredWork(fs::path filepath, fs::path document, std::function<void(Outcome)> callback);

    /// Runs it now, or once no file is on its way and nobody is asked whether to close the document: for questions
    /// which must not lie over those
    /// Never once the program ends.
    void runWhenIdle(std::function<void()> fn);

    /// The file on its way is not wanted any more, whether it is read, waits for a job or for an answer: the open
    /// notebook stays. Nothing happens if there is none.
    /// @return false if who heard of that has begun something else, which is newer than what the caller is about to do,
    /// or if this is gone
    bool cancelImport();
    /// The file which is being read. Empty: none
    fs::path getImportedFile() const;

    /// Whether a file which is dropped on the window is opened. Else it is tried as a picture for the page
    bool isOpenedByADrop(const fs::path& filepath) const;
    /// Whether the name has an extension which no format takes, and the file is no notebook all the same
    bool hasUnknownExtension(const fs::path& filepath) const;
    /// Says that files with this extension are not known, and where more formats may come from
    void showUnknownExtension(const fs::path& filepath);

private:
    /// Tells whether a file was written since
    struct Stamp {
        fs::file_time_type time;
        uintmax_t size;
        bool operator==(const Stamp&) const = default;

        static std::optional<Stamp> of(const fs::path& file);
    };

    /// A file on its way to the window
    struct Opening {
        fs::path file;                          ///< As asked for
        std::function<void(Outcome)> callback;  ///< Empty once it was called
        int scrollToPage = -1;
        bool inPlaceOfItsNotebook = false;  ///< Opens a PDF also if there is a notebook beside it
        bool askAboutChanges = true;
        bool forceClose = false;
        std::shared_ptr<xoj::importing::ImportFormat> format;  ///< Decided by the extension if there is none yet

        std::shared_ptr<xoj::importing::ImportFormat> reader;  ///< `format`, or the one of the notebook beside the file
        fs::path read;                                         ///< `file`, or the notebook beside it
        /// Of an emergency save or an autosave: the path of the document it was made of
        std::optional<fs::path> restoredDocument;

        uint64_t readNumber = 0;              ///< Of the reading which goes on. 0: none
        std::optional<Stamp> stamp;           ///< Of `read`, when reading began
        std::function<void()> closeQuestion;  ///< About the format, while it is open
    };

    /// The last one is dropped for this one. @return false if yet another one has come
    bool overtake(const std::shared_ptr<Opening>& opening);
    /// Ends reading and the question about the format
    static void stop(Opening& opening);
    /// stop(), takes back its request to close the document, and tells the one who asked for the file
    void drop(Opening& opening);

    void begin(const std::shared_ptr<Opening>& opening);
    /// When no job holds the document, unless the opening was dropped by then
    void whenFree(const std::shared_ptr<Opening>& opening, std::function<void()> next);
    void openWhenFree(const std::shared_ptr<Opening>& opening);
    /// Decides who reads the file
    void open(const std::shared_ptr<Opening>& opening);
    void askForFormat(const std::shared_ptr<Opening>& opening,
                      std::vector<std::shared_ptr<xoj::importing::ImportFormat>> formats);
    void read(const std::shared_ptr<Opening>& opening);
    /// Something has to come first: a question, or the end of a long import
    void showWhileWaiting(Opening& opening);
    void finishReading(const std::shared_ptr<Opening>& opening, uint64_t number, xoj::importing::ImportResult result);
    void closeAndReplace(const std::shared_ptr<Opening>& opening, xoj::importing::ImportedNotebook notebook);
    void replace(const std::shared_ptr<Opening>& opening, xoj::importing::ImportedNotebook notebook);
    void finish(const std::shared_ptr<Opening>& opening, Outcome outcome);
    bool isIdle() const;
    void runIfIdle();

    /// The notebook beside the file, if that is what is opened
    fs::path getFileToRead(const Opening& opening) const;
    /// What was read is not what would be read now: the file has changed or is gone, or there is a notebook beside it
    bool isOutdated(const Opening& opening) const;
    void showFailure(const Opening& opening, const xoj::importing::ImportFailure& failure);
    void replaceByNewDocument();

    const xoj::importing::ImportFormatRegistry* formats;
    std::shared_ptr<xoj::importing::NotebookImport> notebooks;
    DocumentCloser* closer;
    DocumentReplacer* replacer;
    FileDialogs* dialogs;
    Host host;
    /// The one on its way
    std::shared_ptr<Opening> current;
    uint64_t lastReadNumber = 0;
    std::vector<std::function<void()>> waitingForIdle;
    xoj::util::AliveFlag aliveFlag;
};
