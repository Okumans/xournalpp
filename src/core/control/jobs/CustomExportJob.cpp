#include "CustomExportJob.h"

#include <memory>   // for unique_ptr
#include <utility>  // for move

#include "control/Control.h"                          // for Control
#include "control/exportformat/ExportFormatRegistry.h"  // for portedFormat
#include "control/jobs/BaseExportJob.h"                 // for BaseExportJob::ExportType
#include "control/jobs/ExportParameters.h"            // for ExportParameters
#include "control/xojfile/LegacyXoppExportHandler.h"  // for LegacyXoppExportHandler
#include "control/xojfile/XojExportHandler.h"         // for XojExportHandler
#include "model/Document.h"                           // for Document
#include "util/XojMsgBox.h"                           // for XojMsgBox
#include "util/i18n.h"                                // for _, FS, _F

#include "ImageExport.h"  // for ImageExport, EXPORT_GR...
#include "SaveJob.h"      // for SaveJob


CustomExportJob::CustomExportJob(Control* control, fs::path output, std::unique_ptr<ExportParameters> params):
        BaseExportJob(control, _("Custom Export")), parameters(std::move(params)) {
    this->filepath = std::move(output);
}

CustomExportJob::~CustomExportJob() = default;

/**
 * Create one Graphics file per page
 */
void CustomExportJob::exportGraphics() {
    ImageExport imgExport(control->getDocument(), filepath, parameters->format, parameters->backgroundType,
                          parameters->pageRanges);
    if (parameters->format == EXPORT_GRAPHICS_PNG) {
        imgExport.setQualityParameter(parameters->qualityParameter);
    }
    imgExport.exportGraphics(control);
    errorMsg = imgExport.getLastErrorMsg();
}

template <class Handler>
void CustomExportJob::runXmlExport() {
    SaveJob::updatePreview(control);
    Document* doc = this->control->getDocument();

    Handler h;
    doc->lock_shared();
    h.prepareSave(doc, filepath);
    h.saveTo(filepath, this->control);
    doc->unlock_shared();

    if (!h.getErrorMessage().empty()) {
        this->lastError = FS(_F("Save file error: {1}") % h.getErrorMessage());

        callAfterRun();
    }
}

void CustomExportJob::run() {
    if (const auto* format = xoj::exporting::portedFormat(parameters->format)) {
        this->errorMsg = format->run(control, this->filepath, *parameters);
        if (!this->errorMsg.empty()) {
            callAfterRun();
        }
    } else if (parameters->format == EXPORT_XOJ) {
        runXmlExport<XojExportHandler>();
    } else if (parameters->format == EXPORT_XOPP_LEGACY) {
        runXmlExport<LegacyXoppExportHandler>();
    } else {
        exportGraphics();
        if (!this->errorMsg.empty()) {
            callAfterRun();
        }
    }
}

void CustomExportJob::afterRun() {
    const std::string& msg = !this->lastError.empty() ? this->lastError : this->errorMsg;
    if (!msg.empty()) {
        XojMsgBox::showErrorToUser(control->getGtkWindow(), msg);
    }
}
