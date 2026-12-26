#include "BaseExportJob.h"

#include <utility>  // for move

#include "control/Control.h"                     // for Control
#include "control/exportformat/BackgroundPdf.h"  // for refusalToWrite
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
        errorMsg = xoj::exporting::refusalToWrite(*doc, file);
        return errorMsg.empty();
    } catch (const fs::filesystem_error& e) {
        errorMsg = FS(_F("Failed to resolve path with the following error:\n{1}") % e.what());
    }
    return false;
}

void BaseExportJob::afterRun() {
    if (!this->errorMsg.empty()) {
        // The window stays for the user to read this, and to try again
        control->getDocumentCloser().cancelWaitingCloses();
        XojMsgBox::showErrorToUser(control->getGtkWindow(), this->errorMsg);
    }
}
