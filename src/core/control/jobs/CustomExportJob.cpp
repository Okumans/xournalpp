#include "CustomExportJob.h"

#include <algorithm>     // for count_if
#include <memory>        // for unique_ptr
#include <system_error>  // for error_code
#include <utility>  // for move

#include "control/Control.h"                          // for Control
#include "control/exportformat/ExportFormat.h"        // for ExportFormat
#include "control/jobs/BaseExportJob.h"               // for BaseExportJob
#include "control/jobs/ExportParameters.h"            // for ExportParameters
#include "control/jobs/XournalScheduler.h"            // for XournalScheduler
#include "util/PlaceholderString.h"                   // for PlaceholderString
#include "util/XojMsgBox.h"                           // for XojMsgBox
#include "util/i18n.h"                                // for _, FS, _F


CustomExportJob::CustomExportJob(Control* control, fs::path output, std::unique_ptr<ExportParameters> params):
        CustomExportJob(control, control->handToOutput(), std::move(output), std::move(params)) {}

CustomExportJob::CustomExportJob(Control* control, OutputSource source, fs::path output,
                                 std::unique_ptr<ExportParameters> params):
        BaseExportJob(control, _("Custom Export"), std::move(source)), parameters(std::move(params)) {
    this->filepath = std::move(output);
    this->write = parameters->format->prepare(control, this->source, this->filepath, *parameters);
}

CustomExportJob::~CustomExportJob() = default;

void CustomExportJob::start(Control* control, fs::path output, std::unique_ptr<ExportParameters> params) {
    // What is exported is what there is now, however long the question below takes to answer
    OutputSource source = control->handToOutput();
    const auto files = params->format->getOutputFiles(source, output, *params);
    // The file chooser has asked about the name the user typed, but not about any other
    const auto inTheWay = std::count_if(files.begin(), files.end(), [&output](const fs::path& file) {
        std::error_code ec;
        return file != output && fs::exists(file, ec);
    });

    auto schedule = [control, source = std::move(source), output, params = std::move(params)]() mutable {
        auto* job = new CustomExportJob(control, std::move(source), std::move(output), std::move(params));
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    };
    if (inTheWay == 0) {
        schedule();
        return;
    }
    XojMsgBox::askQuestion(control->getGtkWindow(), _("Replace existing files?"),
                           FS(_F("Files of this export which already exist and would be replaced: {1}") % inTheWay),
                           {{_("Cancel"), GTK_RESPONSE_CANCEL}, {_("Replace"), GTK_RESPONSE_OK}},
                           control->getAliveToken().bind([schedule = std::move(schedule)](int response) mutable {
                               if (response == GTK_RESPONSE_OK) {
                                   schedule();
                               }
                           }),
                           GTK_RESPONSE_CANCEL);
}

void CustomExportJob::run() {
    this->errorMsg = this->write();
    if (!this->errorMsg.empty()) {
        callAfterRun();
    }
}
