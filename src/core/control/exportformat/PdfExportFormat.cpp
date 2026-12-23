#include "PdfExportFormat.h"

#include <memory>  // for unique_ptr

#include "control/Control.h"                      // for Control
#include "control/jobs/BaseExportJob.h"           // for testExportTarget
#include "control/jobs/ExportParameters.h"        // for ExportParameters
#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileTypes
#include "model/Document.h"                       // for Document
#include "pdf/base/XojPdfExport.h"                // for XojPdfExport
#include "pdf/base/XojPdfExportFactory.h"         // for XojPdfExportFactory

namespace xoj::exporting {

const xoj::FileType& PdfExportFormat::getFileType() const { return xoj::FileTypes::PDF; }

ExportCapabilities PdfExportFormat::getCapabilities() const {
    return {.pageRanges = true, .progressiveLayers = true, .pdfBackend = true};
}

std::string PdfExportFormat::run(Control* control, const fs::path& target, const ExportParameters& parameters) const {
    Document* doc = control->getDocument();
    std::string errorMsg;
    if (!testExportTarget(doc, target, errorMsg)) {
        return errorMsg;
    }
    // don't lock the page here for the whole flow, else we get a dead lock...
    // the ui is blocked, so there should be no changes...
    std::unique_ptr<XojPdfExport> pdfe = XojPdfExportFactory::createExport(doc, control, parameters.pdfExportBackend);

    pdfe->setExportBackground(parameters.backgroundType);

    if (!pdfe->createPdf(target, parameters.pageRanges, parameters.progressiveMode)) {
        errorMsg = pdfe->getLastError();
    }
    return errorMsg;
}

}  // namespace xoj::exporting
