/*
 * Xournal++
 *
 * Asks what to do about a notebook whose PDF file is gone, and does it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/raii/AliveFlag.h"  // for AliveFlag

#include "filesystem.h"  // for path

class FileDialogs;
class PageBackgroundChangeController;

struct MissingPdfData {
    bool wasPdfAttached;
    fs::path missingFileName;
};

class MissingPdfQuestion final {
public:
    MissingPdfQuestion(PageBackgroundChangeController& pageBackgroundChangeController, FileDialogs& dialogs);

    /**
     * Prompt the user that the PDF background is missing and offer solution options
     * @param filepath The notebook, which is the open document now
     */
    void promptMissingPdf(const MissingPdfData& missingPdf, const fs::path& filepath);

private:
    /**
     * Handle the response from the missing PDF dialog
     */
    void missingPdfDialogResponseHandler(fs::path proposedPdfFilepath, int responseId);

    PageBackgroundChangeController* pageBackgroundChangeController;
    FileDialogs* dialogs;
    xoj::util::AliveFlag aliveFlag;
};
