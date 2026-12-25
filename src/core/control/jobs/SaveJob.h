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

#include "BlockingJob.h"  // for BlockingJob
#include "filesystem.h"   // for path

class Control;


class SaveJob: public BlockingJob {
public:
    /**
     * @param saveAs Where to write, if not to the document's own file. The document gets that path once it is there.
     * @param contentId The document the request is for, see Document::getContentId(): the current one by default. If it
     * has been replaced when the job runs, nothing is written.
     *
     * To be constructed in the UI thread: what is written is read from the document at once, as the canvas takes input
     * until the file is there. run() renders the preview and writes.
     */
    SaveJob(
            Control* control, std::function<void(bool)> = [](bool) {}, std::optional<fs::path> saveAs = std::nullopt,
            std::optional<uint64_t> contentId = std::nullopt);

protected:
    ~SaveJob() override;

public:
    void run() override;

    /// Renders the preview of the document and keeps it there
    static void updatePreview(Control* control);
    /**
     * updatePreview(), and the result goes into `handler`, unless the document is not the one with `contentId` anymore.
     * Takes as long as rendering the first page: not for the UI thread.
     */
    static void addPreview(Control* control, SaveHandler& handler, uint64_t contentId);

protected:
    void afterRun() override;

private:
    bool save();

    std::optional<fs::path> saveAs;
    uint64_t contentId = 0;
    /// The document was replaced while the job was underway: what follows the save is not for the new one
    bool documentReplaced = false;
    std::string lastError;
    /// The contents of the file, built by the constructor
    SaveHandler handler;
    fs::path target;
    bool createBackup = false;
    /// The state of the document that `handler` holds
    UndoRedoHandler::StateId savedState = 0;
    /// Called after saving, with boolean parameter true on success, false on failure (error)
    std::function<void(bool)> callback;
};
