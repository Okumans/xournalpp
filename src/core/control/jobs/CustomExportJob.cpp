#include "CustomExportJob.h"

#include <memory>        // for unique_ptr
#include <utility>  // for move

#include "control/Control.h"                          // for Control
#include "control/exportformat/ExportFormat.h"        // for ExportFormat
#include "control/jobs/BaseExportJob.h"               // for BaseExportJob
#include "control/jobs/ExportParameters.h"            // for ExportParameters
#include "control/jobs/XournalScheduler.h"            // for XournalScheduler
#include "util/i18n.h"                                // for _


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

    const Document& doc = *source.document();  // Stays where it is when the source is moved
    auto schedule = [control, source = std::move(source), output, params = std::move(params)]() mutable {
        auto* job = new CustomExportJob(control, std::move(source), std::move(output), std::move(params));
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    };
    askBeforeExport(control, doc, files, output, std::move(schedule));
}

void CustomExportJob::run() {
    this->errorMsg = this->write();
    if (!this->errorMsg.empty()) {
        callAfterRun();
    }
}
