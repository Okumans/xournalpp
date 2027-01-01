#include "ExportHelper.h"

#include <algorithm>  // for max
#include <memory>     // for unique_ptr, allocator
#include <stdexcept>  // for invalid_argument, runtime_error
#include <string>     // for string

#include <gio/gio.h>  // for g_file_new_for_commandlin...
#include <glib.h>     // for g_message, g_error

#include "control/OutputSource.h"                  // for OutputSource
#include "control/exportformat/BackgroundPdf.h"    // for refusalToExport, sourceAmong
#include "control/exportformat/PngExportFormat.h"  // for PngExportFormat
#include "control/exportformat/SvgExportFormat.h"  // for SvgExportFormat
#include "control/jobs/ExportParameters.h"         // for EXPORT_FORMAT
#include "control/jobs/ImageExport.h"              // for ImageExport, EXPORT_GRAPH...
#include "control/jobs/ProgressListener.h"         // for DummyProgressListener
#include "model/Document.h"                        // for Document
#include "pdf/base/XojPdfExport.h"                 // for XojPdfExport
#include "pdf/base/XojPdfExportFactory.h"          // for XojPdfExportFactory
#include "util/ElementRange.h"                     // for parse, PageRangeVector
#include "util/StringUtils.h"                      // for char_cast, toLowerCase
#include "util/i18n.h"                             // for _
#include "util/raii/GObjectSPtr.h"                 // for GObjectSPtr

#include "filesystem.h"  // for operator==, path

namespace ExportHelper {

auto isImageFileName(const fs::path& file) -> bool {
    const std::string extension = StringUtils::toLowerCase(std::string(char_cast(file.extension().u8string())));
    return extension == ".svg" || extension == ".png";
}

void exportImg(const OutputSource& source, fs::path outfile, const char* range, const char* layerRange, int pngDpi,
               int pngWidth, int pngHeight, ExportBackgroundType exportBackground) {

    Document* doc = source.document();

    // SVG by the extension in any case, anything else is written as PNG
    const xoj::exporting::PngExportFormat png;
    const xoj::exporting::SvgExportFormat svg;
    const xoj::exporting::PageImageExportFormat& format =
            StringUtils::toLowerCase(std::string(char_cast(outfile.extension().u8string()))) == ".svg" ?
                    static_cast<const xoj::exporting::PageImageExportFormat&>(svg) :
                    png;

    PageRangeVector exportRange;
    if (range) {
        exportRange = ElementRange::parse(range, doc->getPageCount());
    } else {
        exportRange.emplace_back(0, doc->getPageCount() - 1);
    }

    DummyProgressListener progress;

    ImageExport imgExport(source, std::move(outfile), format, exportBackground, exportRange);

    if (format.getCapabilities().imageQuality) {
        if (pngDpi > 0) {
            imgExport.setQualityParameter(EXPORT_QUALITY_DPI, pngDpi);
        } else if (pngWidth > 0) {
            imgExport.setQualityParameter(EXPORT_QUALITY_WIDTH, pngWidth);
        } else if (pngHeight > 0) {
            imgExport.setQualityParameter(EXPORT_QUALITY_HEIGHT, pngHeight);
        }
    }

    imgExport.setLayerRange(layerRange);

    // Neither the command line nor a plugin can be asked
    if (const auto source = xoj::exporting::sourceAmong(*doc, imgExport.getOutputFiles())) {
        throw std::runtime_error{xoj::exporting::refusalToReplaceSource(*source)};
    }

    imgExport.exportGraphics(&progress);

    std::string errorMsg = imgExport.getLastErrorMsg();
    if (!errorMsg.empty()) {
        throw std::runtime_error(errorMsg);
    }

    g_message("%s", _("Image file successfully created"));
}

void exportPdf(const OutputSource& source, const fs::path& output, const char* range, const char* layerRange,
               ExportBackgroundType exportBackground, bool progressiveMode, PdfExportBackend backend) {
    Document* doc = source.document();
    std::unique_ptr<XojPdfExport> pdfe = XojPdfExportFactory::createExport(source, nullptr, backend);
    pdfe->setExportBackground(exportBackground);

    if (const auto refusal = xoj::exporting::refusalToExport(*doc, output); !refusal.empty()) {
        throw std::invalid_argument{refusal};
    }
    // Neither the command line nor a plugin can be asked
    if (const auto source = xoj::exporting::sourceAmong(*doc, {output})) {
        throw std::invalid_argument{xoj::exporting::refusalToReplaceSource(*source)};
    }

    bool exportSuccess = 0;  // Return of the export job

    pdfe->setLayerRange(layerRange);

    if (range) {
        // Parse the range
        PageRangeVector exportRange = ElementRange::parse(range, doc->getPageCount());
        // Do the export
        exportSuccess = pdfe->createPdf(output, exportRange, progressiveMode);
    } else {
        exportSuccess = pdfe->createPdf(output, progressiveMode);
    }

    if (!exportSuccess) {
        throw std::runtime_error{pdfe->getLastError()};
    }

    g_message("%s", _("PDF file successfully created"));
}

}  // namespace ExportHelper
