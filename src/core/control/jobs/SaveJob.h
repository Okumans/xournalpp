/*
 * Xournal++
 *
 * A job which saves a Document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint64_t
#include <functional>
#include <optional>  // for optional
#include <string>    // for string

#include "control/xojfile/SaveHandler.h"  // for SaveHandler
#include "undo/UndoRedoHandler.h"         // for UndoRedoHandler
#include "util/FileFingerprint.h"         // for FileFingerprint
#include "util/raii/CairoWrappers.h"      // for CairoSurfaceSPtr

#include "BlockingJob.h"  // for BlockingJob
#include "filesystem.h"   // for path

class Control;


class SaveJob: public BlockingJob {
public:
    /// Passed when retrying a save after the user chose "Overwrite" on an external-change prompt
    struct OverwriteOptions {
        /// The on-disk version shown in the prompt; if the file changes again before replace, prompt again
        std::optional<Util::FileFingerprint> agreedDiskFingerprint;
    };

    /**
     * @param saveAs Where to write, if not to the document's own file. The document gets that path once it is there.
     * @param contentId The document the request is for, see Document::getContentId(): the current one by default. If it
     * has been replaced when the job runs, nothing is written.
     * @param overwrite If set, keep the replaced file next to the new one, regardless of session backup settings.
     *
     * To be constructed in the UI thread: what is written is read from the document at once, as the canvas takes input
     * until the file is there. run() renders the preview and writes.
     */
    SaveJob(
            Control* control, std::function<void(bool)> = [](bool) {}, std::optional<fs::path> saveAs = std::nullopt,
            std::optional<uint64_t> contentId = std::nullopt, std::optional<OverwriteOptions> overwrite = std::nullopt);

protected:
    ~SaveJob() override;

public:
    void run() override;

    /**
     * The picture of the first page of a document, for its file. Null without a page.
     * @param contentId gets Document::getContentId() of what was drawn
     */
    static xoj::util::CairoSurfaceSPtr drawPreview(const Document& doc, uint64_t* contentId = nullptr);
    /// Renders the preview of the document in the window and keeps it there
    static void updatePreview(Control* control);
    /**
     * updatePreview(), and the result goes into `handler`, unless the document is not the one with `contentId` anymore.
     * Takes as long as rendering the first page: not for the UI thread.
     */
    static void addPreview(Control* control, SaveHandler& handler, uint64_t contentId);

protected:
    void afterRun() override;

private:
    struct ExternalChange {
        fs::file_time_type knownMtime{};
        fs::file_time_type diskMtime{};
        std::optional<Util::FileFingerprint> diskFingerprint;
    };

    bool save();
    bool detectExternalChange();
    void askAboutExternalChange();

    std::optional<fs::path> saveAs;
    uint64_t contentId = 0;
    /// The document was replaced while the job was underway: what follows the save is not for the new one
    bool documentReplaced = false;
    std::string lastError;
    std::string refusal;  ///< Why nothing is written, known from the start
    /// The contents of the file, built by the constructor
    SaveHandler handler;
    fs::path target;
    bool createBackup = false;
    bool retainBackup = false;
    std::optional<Util::FileFingerprint> expectedFingerprint;
    std::optional<ExternalChange> externalChange;
    /// The state of the document that `handler` holds
    UndoRedoHandler::StateId savedState = 0;
    /// Called after saving, with boolean parameter true on success, false on failure (error)
    std::function<void(bool)> callback;
};
