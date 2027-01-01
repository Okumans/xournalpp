#include "PdfExportFormat.h"

#include <memory>        // for unique_ptr
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"                      // for Control
#include "control/OutputSource.h"                 // for OutputSource
#include "control/exportformat/BackgroundPdf.h"   // for testExportTarget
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

std::string PdfExportFormat::run(Control* control, const OutputSource& source, const fs::path& target,
                                 const ExportParameters& parameters, ProgressListener& listener) const {
    Document* doc = source.document();
    std::string errorMsg;
    if (!testExportTarget(*doc, target, errorMsg)) {
        return errorMsg;
    }
    // The exporter takes the document lock itself, page by page: the canvas takes input meanwhile
    std::unique_ptr<XojPdfExport> pdfe;
    {
        std::shared_lock lock(*doc);
        pdfe = XojPdfExportFactory::createExport(source, &listener, parameters.pdfExportBackend);
    }

    pdfe->setExportBackground(parameters.backgroundType);

    if (!pdfe->createPdf(target, parameters.pageRanges, parameters.progressiveMode)) {
        errorMsg = pdfe->getLastError();
    }
    return errorMsg;
}

}  // namespace xoj::exporting
