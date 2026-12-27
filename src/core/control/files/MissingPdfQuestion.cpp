#include "MissingPdfQuestion.h"

#include <functional>  // for bind
#include <memory>      // for make_unique
#include <regex>       // for regex
#include <string>      // for string
#include <utility>     // for move
#include <vector>      // for vector

#include "control/PageBackgroundChangeController.h"  // for PageBackgroundChangeController
#include "model/Document.h"                          // for Document
#include "model/DocumentHandler.h"                   // for DocumentHandler
#include "model/PageType.h"                          // for PageType
#include "model/XojPage.h"                           // for XojPage
#include "undo/MissingPdfUndoAction.h"               // for MissingPdfUndoAction
#include "undo/UndoRedoHandler.h"                    // for UndoRedoHandler
#include "util/PathUtil.h"                           // for toDisplayName
#include "util/i18n.h"                               // for _, FS, _F

#include "FileDialogs.h"  // for FileDialogs

MissingPdfQuestion::MissingPdfQuestion(PageBackgroundChangeController& papers, Document& doc, UndoRedoHandler& undoRedo,
                                       DocumentHandler& events, FileDialogs& dialogs):
        papers(&papers), doc(&doc), undoRedo(&undoRedo), events(&events), dialogs(&dialogs) {}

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
                usePdf(proposedPdfFilepath, true);
            }
            break;
        case MissingPdfDialogOptions::SELECT_OTHER:
            aliveFlag.post([this]() {
                dialogs->choosePdf(aliveFlag.bind([this](fs::path path, bool attachPdf) {
                    if (!path.empty()) {
                        usePdf(path, attachPdf);
                    }
                }));
            });
            break;
        case MissingPdfDialogOptions::REMOVE:
            this->papers->applyBackgroundToAllPages(PageType(PageTypeFormat::Plain), [](const XojPage& page) {
                return page.getBackgroundType().isPdfPage();
            });
            break;
        default:
            break;
    }
}

void MissingPdfQuestion::usePdf(const fs::path& file, bool attachPdf) {
    const fs::path oldFile = doc->getPdfFilepath();
    const bool wasAttached = doc->isAttachPdf();

    if (!doc->readPdf(file, false, attachPdf)) {
        dialogs->showError(FS(_F("Error reading PDF: {1}") % doc->getLastErrorMsg()));
        return;
    }
    events->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
    undoRedo->addUndoAction(std::make_unique<MissingPdfUndoAction>(oldFile, wasAttached));
}
