#include "BaseExportJob.h"

#include <optional>      // for optional
#include <system_error>  // for error_code
#include <utility>       // for move

#include "control/Control.h"                     // for Control
#include "control/exportformat/BackgroundPdf.h"  // for refusalToExport, sourceAmong
#include "control/files/DocumentCloser.h"        // for DocumentCloser
#include "control/jobs/BlockingJob.h"   // for BlockingJob
#include "model/Document.h"             // for Document
#include "util/PathUtil.h"              // for toDisplayName
#include "util/XojMsgBox.h"             // for XojMsgBox
#include "util/i18n.h"                  // for _, FS, _F

BaseExportJob::BaseExportJob(Control* control, const std::string& name):
        BaseExportJob(control, name, control->handToOutput()) {}

BaseExportJob::BaseExportJob(Control* control, const std::string& name, OutputSource source):
        BlockingJob(control, name), source(std::move(source)) {}

BaseExportJob::~BaseExportJob() = default;

auto testExportTarget(Document* doc, const fs::path& file, std::string& errorMsg) -> bool {
    try {
        if (file.empty()) {
            return false;
        }
        if (!fs::is_directory(file.parent_path())) {
            errorMsg = FS(_F("The folder \"{1}\" does not exist.") % Util::toDisplayName(file.parent_path()));
            return false;
        }
        errorMsg = xoj::exporting::refusalToExport(*doc, file);
        return errorMsg.empty();
    } catch (const fs::filesystem_error& e) {
        errorMsg = FS(_F("Failed to resolve path with the following error:\n{1}") % e.what());
    }
    return false;
}

void askBeforeExport(Control* control, const Document& doc, const std::vector<fs::path>& files, const fs::path& chosen,
                     xoj::util::move_only_function<void()> go) {
    // Nobody is asked about what is refused afterwards
    for (const auto& file: files) {
        if (const std::string refusal = xoj::exporting::refusalToExport(doc, file); !refusal.empty()) {
            XojMsgBox::showErrorToUser(control->getGtkWindow(), refusal);
            return;
        }
    }
    const std::optional<xoj::exporting::ExportSource> source = xoj::exporting::sourceAmong(doc, files);
    size_t others = 0;
    for (const auto& file: files) {
        std::error_code ec;
        if (file != chosen && !(source && file == source->file) && fs::exists(file, ec)) {
            ++others;
        }
    }
    if (!source && others == 0) {
        go();
        return;
    }

    std::string heading = _("Replace existing files?");
    std::string details;
    if (!source) {
        details = FS(_F("Files of this export which already exist and would be replaced: {1}") % others);
    } else {
        heading = _("Replace the original file?");
        const std::string name = Util::toDisplayName(source->file.filename());
        if (source->isOriginalPdf) {
            details = FS(_F("\"{1}\" is the original PDF which you opened. This export will replace it. The original "
                            "cannot be brought back.") %
                         name);
        } else {
            details = FS(_F("\"{1}\" is the file this notebook was made from. This export will replace it.") % name);
            if (source->readPartly) {
                details += std::string(" ") + _("What Xournal++ could not read from it will be lost.");
            }
        }
        if (others != 0) {
            details += "\n" + FS(PlaceholderString(ngettext("{1} other file of this export will be replaced too.",
                                                            "{1} other files of this export will be replaced too.",
                                                            others)) %
                                 others);
        }
    }
    XojMsgBox::askQuestion(control->getGtkWindow(), heading, details,
                           {{_("Cancel"), GTK_RESPONSE_CANCEL},
                            {_("Replace"), GTK_RESPONSE_OK, ADW_RESPONSE_DESTRUCTIVE}},
                           control->getAliveToken().bind([go = std::move(go)](int response) mutable {
                               if (response == GTK_RESPONSE_OK) {
                                   go();
                               }
                           }),
                           GTK_RESPONSE_CANCEL);
}

void BaseExportJob::afterRun() {
    if (!this->errorMsg.empty()) {
        // The window stays for the user to read this, and to try again
        control->getDocumentCloser().cancelWaitingCloses();
        XojMsgBox::showErrorToUser(control->getGtkWindow(), this->errorMsg);
    }
}
