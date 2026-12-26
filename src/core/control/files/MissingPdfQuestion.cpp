#include "MissingPdfQuestion.h"

#include <functional>  // for bind
#include <regex>       // for regex
#include <string>      // for string
#include <utility>     // for move
#include <vector>      // for vector

#include "control/PageBackgroundChangeController.h"  // for PageBackgroundChangeController
#include "model/PageType.h"                          // for PageType
#include "model/XojPage.h"                           // for XojPage
#include "util/PathUtil.h"                           // for toDisplayName
#include "util/i18n.h"                               // for _, FS, _F

#include "FileDialogs.h"  // for FileDialogs

MissingPdfQuestion::MissingPdfQuestion(PageBackgroundChangeController& pageBackgroundChangeController,
                                       FileDialogs& dialogs):
        pageBackgroundChangeController(&pageBackgroundChangeController), dialogs(&dialogs) {}

enum class MissingPdfDialogOptions : gint { USE_PROPOSED, SELECT_OTHER, REMOVE, CANCEL };

void MissingPdfQuestion::promptMissingPdf(const MissingPdfData& missingPdf, const fs::path& filepath) {
    const fs::path& missingFilePath = missingPdf.missingFileName;

    // create error message
    std::string parentFolderPath;
    std::string filename;
#if defined(WIN32)
    parentFolderPath = missingFilePath.parent_path().string();
    filename = missingFilePath.filename().string();
#else
    // since POSIX systems detect the whole Windows path as a filename, this checks whether missingFilePath
    // contains a Windows path
    std::regex regex(R"([A-Z]:\\(?:.*\\)*(.*))");
    std::cmatch matchInfo;

    if (std::regex_match(missingFilePath.filename().string().c_str(), matchInfo, regex) && matchInfo[1].matched) {
        parentFolderPath = missingFilePath.filename().string();
        filename = matchInfo[1].str();
    } else {
        parentFolderPath = missingFilePath.parent_path().string();
        filename = missingFilePath.filename().string();
    }
#endif
    std::string msg;
    if (missingPdf.wasPdfAttached) {
        msg = FS(_F("The attached background file could not be found. It might have been moved, "
                    "renamed or deleted."));
    } else {
        msg = FS(_F("The background file \"{1}\" could not be found. It might have been moved, renamed or "
                    "deleted.\nIt was last seen at: \"{2}\"") %
                 filename % parentFolderPath);
    }

    // try to find file in current directory
    auto proposedPdfFilepath = filepath.parent_path() / filename;
    bool proposePdfFile = !missingPdf.wasPdfAttached && !filename.empty() && fs::exists(proposedPdfFilepath) &&
                          !fs::is_directory(proposedPdfFilepath);
    if (proposePdfFile) {
        msg += FS(_F("\nProposed replacement file: \"{1}\"") % Util::toDisplayName(proposedPdfFilepath));
    }

    // show the dialog
    std::vector<XojMsgBox::Button> buttons = {
            {_("Select another PDF"), static_cast<int>(MissingPdfDialogOptions::SELECT_OTHER)},
            {_("Remove PDF Background"), static_cast<int>(MissingPdfDialogOptions::REMOVE)},
            {_("Cancel"), static_cast<int>(MissingPdfDialogOptions::CANCEL)}};
    if (proposePdfFile) {
        buttons.insert(buttons.begin(),
                       {_("Use proposed PDF"), static_cast<int>(MissingPdfDialogOptions::USE_PROPOSED)});
    }
    dialogs->ask(_("Missing PDF background file"), msg, buttons,
                 aliveFlag.bind(std::bind(&MissingPdfQuestion::missingPdfDialogResponseHandler, this,
                                          proposedPdfFilepath, std::placeholders::_1)));
}

void MissingPdfQuestion::missingPdfDialogResponseHandler(fs::path proposedPdfFilepath, int responseId) {
    switch (static_cast<MissingPdfDialogOptions>(responseId)) {
        case MissingPdfDialogOptions::USE_PROPOSED:
            if (!proposedPdfFilepath.empty()) {
                this->pageBackgroundChangeController->changePdfPagesBackground(proposedPdfFilepath, true);
            }
            break;
        case MissingPdfDialogOptions::SELECT_OTHER:
            aliveFlag.post([this]() {
                dialogs->choosePdf(aliveFlag.bind([this](fs::path path, bool attachPdf) {
                    if (!path.empty()) {
                        this->pageBackgroundChangeController->changePdfPagesBackground(path, attachPdf);
                    }
                }));
            });
            break;
        case MissingPdfDialogOptions::REMOVE:
            this->pageBackgroundChangeController->applyBackgroundToAllPages(
                    PageType(PageTypeFormat::Plain),
                    [](const XojPage& page) { return page.getBackgroundType().isPdfPage(); });
            break;
        default:
            break;
    }
}
