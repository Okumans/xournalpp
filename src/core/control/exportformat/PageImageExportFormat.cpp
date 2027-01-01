#include "PageImageExportFormat.h"

#include "control/Control.h"           // for Control
#include "control/OutputSource.h"      // for OutputSource
#include "control/jobs/ImageExport.h"  // for ImageExport

namespace xoj::exporting {

std::string PageImageExportFormat::run(Control* control, const OutputSource& source, const fs::path& target,
                                       const ExportParameters& parameters, ProgressListener& listener) const {
    ImageExport imgExport(source, target, *this, parameters.backgroundType, parameters.pageRanges);
    imgExport.setQualityParameter(parameters.qualityParameter);
    imgExport.exportGraphics(&listener);
    return imgExport.getLastErrorMsg();
}

std::vector<fs::path> PageImageExportFormat::getOutputFiles(const OutputSource& source, const fs::path& target,
                                                            const ExportParameters& parameters) const {
    return ImageExport(source, target, *this, parameters.backgroundType, parameters.pageRanges).getOutputFiles();
}

}  // namespace xoj::exporting
