#include "CustomExportJob.h"

#include <memory>   // for unique_ptr
#include <utility>  // for move

#include "control/Control.h"                          // for Control
#include "control/exportformat/ExportFormat.h"        // for ExportFormat
#include "control/jobs/BaseExportJob.h"               // for BaseExportJob
#include "control/jobs/ExportParameters.h"            // for ExportParameters
#include "util/i18n.h"                                // for _, FS, _F


CustomExportJob::CustomExportJob(Control* control, fs::path output, std::unique_ptr<ExportParameters> params):
        BaseExportJob(control, _("Custom Export")), parameters(std::move(params)) {
    this->filepath = std::move(output);
    this->write = parameters->format->prepare(control, this->source, this->filepath, *parameters);
}

CustomExportJob::~CustomExportJob() = default;

void CustomExportJob::run() {
    this->errorMsg = this->write();
    if (!this->errorMsg.empty()) {
        callAfterRun();
    }
}
