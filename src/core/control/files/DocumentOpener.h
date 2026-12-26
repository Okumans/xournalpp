/*
 * Xournal++
 *
 * Makes a new document, or opens a file: a notebook, a PDF, a picture or a page template
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <optional>

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "filesystem.h"  // for path

class DocumentCloser;
class DocumentReplacer;
class FileDialogs;
class MissingPdfQuestion;
class Settings;

class DocumentOpener final {
public:
    struct Host {
        std::function<void(bool busy)> setBusy;
        /// This file is going to be read. Empty: a new document
        std::function<void(const fs::path&)> opening;
        /// This notebook is the document now. Not for restored work
        std::function<void(const fs::path&)> opened;
    };

    DocumentOpener(const Settings& settings, DocumentCloser& closer, DocumentReplacer& replacer,
                   MissingPdfQuestion& missingPdfQuestion, FileDialogs& dialogs, Host host);

    /// Asymchronously closes the current document and replaces it by a new file
    void newFile();

    /// @brief Shows an open file dialog and opens the selected file after closing the previously opened file
    void askToOpenFile();
    /**
     * @brief Asynchronously opens the provided path, safely closes the current opened document and replaces it with the
     * newly parsed file. Calls callback afterwards, with boolean parameter true on success. Leaves the open document
     * as it is in case of failure at any point.
     */
    void openFile(
            fs::path filepath, std::function<void(bool)> callback = [](bool) {}, int scrollToPage = -1,
            bool forceOpen = false);
    /// Shows an open file dialog and opens the selected file
    void askToAnnotatePdf();

    /**
     * (Potentially asynchronously) Opens the given file without saving any previously opened Document. Calls callback
     * afterwards, with boolean parameter true if success. If it fails, the open document stays. WARNING: may lead to
     * data loss if the current Document has not been saved yet.
     */
    void openFileWithoutSavingTheCurrentDocument(fs::path filepath, bool attachToDocument, int scrollToPage,
                                                 std::function<void(bool)> callback);

    /**
     * Asynchronously opens the provided path and parse it as a .xopp or .xoj file. Then forcibly replaces the currently
     * opened document with the new one. Asks the user in case of doubts (e.g. wrong file version) and aborts if the
     * document was not correctly and entirely parsed. Calls callback afterwards, with boolean parameter true on
     * success. WARNING: Be sure the active document has been saved (or discarded) before calling openXoppFile()
     *
     * @param restoredDocument If the file is an emergency save or an autosave: the path of the document it was made of
     */
    void openXoppFile(fs::path filepath, int scrollToPage, std::function<void(bool)> callback,
                      std::optional<fs::path> restoredDocument = std::nullopt);

private:
    /**
     * Opens the provided path and parse it as a PDF file. Then forcibly replaces the currently opened document with a
     * new one based on the PDF. WARNING: Be sure the active document has been saved (or discarded) before calling
     * openPdfFile()
     *
     * @return true on success
     */
    bool openPdfFile(fs::path filepath, bool attachToDocument, int scrollToPage);

    /**
     * Opens the provided path and parse it as a PNG file. Then forcibly replaces the currently opened document with a
     * new one based on the PNG. WARNING: Be sure the active document has been saved (or discarded) before calling
     * openPngFile()
     *
     * @return true on success
     */
    bool openPngFile(fs::path filepath, bool attachToDocument, int scrollToPage);

    /**
     * Opens the provided path and parse it as a .xopt template  file. Then forcibly replaces the currently opened
     * document with a new one based on the template. WARNING: Be sure the active document has been saved (or discarded)
     * before calling openXoptFile()
     *
     * @return true on success
     */
    bool openXoptFile(fs::path filepath);

    const Settings* settings;
    DocumentCloser* closer;
    DocumentReplacer* replacer;
    MissingPdfQuestion* missingPdfQuestion;
    FileDialogs* dialogs;
    Host host;
    xoj::util::AliveFlag aliveFlag;
};
