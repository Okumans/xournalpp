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

#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler

#include "BlockingJob.h"  // for BlockingJob
#include "filesystem.h"   // for path

class Control;


class SaveJob: public BlockingJob {
public:
    /**
     * @param saveAs Where to write, if not to the document's own file. The document gets that path once it is there.
     * @param contentId The document the request is for, see Document::getContentId(): the current one by default. If it
     * has been replaced when the job runs, nothing is written.
     */
    SaveJob(
            Control* control, std::function<void(bool)> = [](bool) {}, std::optional<fs::path> saveAs = std::nullopt,
            std::optional<uint64_t> contentId = std::nullopt);

protected:
    ~SaveJob() override;

public:
    void run() override;

    bool save();

    static void updatePreview(Control* control);

protected:
    void afterRun() override;

private:
    std::optional<fs::path> saveAs;
    uint64_t contentId = 0;
    /// The document was replaced while the job was underway: what follows the save is not for the new one
    bool documentReplaced = false;
    std::string lastError;
    /// The state of the document that save() wrote
    UndoRedoHandler::StateId savedState = 0;
    /// Called after saving, with boolean parameter true on success, false on failure (error)
    std::function<void(bool)> callback;
};
