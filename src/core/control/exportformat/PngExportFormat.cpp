#include "PngExportFormat.h"

#include <cmath>  // for round

#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileTypes
#include "pdf/base/XojPdfPage.h"                  // for XojPdfPage
#include "util/StringUtils.h"                     // for char_cast
#include "util/Util.h"                            // for DPI_NORMALIZATION_FACTOR

namespace xoj::exporting {

const xoj::FileType& PngExportFormat::getFileType() const { return xoj::FileTypes::PNG; }

ExportCapabilities PngExportFormat::getCapabilities() const { return {.pageRanges = true, .imageQuality = true}; }

auto PngExportFormat::createSurface(double width, double height, const fs::path&,
                                    const RasterImageQualityParameter& quality) const -> PageSurface {
    const int value = quality.getValue();
    double scale = 1.0;
    int pixelWidth = 0;
    int pixelHeight = 0;
    // With a fixed width or height, the scale depends on the size of the page
    switch (quality.getQualityCriterion()) {
        case EXPORT_QUALITY_WIDTH:
            scale = static_cast<double>(value) / width;
            pixelWidth = value;
            pixelHeight = static_cast<int>(std::round(height * scale));
            break;
        case EXPORT_QUALITY_HEIGHT:
            scale = static_cast<double>(value) / height;
            pixelWidth = static_cast<int>(std::round(width * scale));
            pixelHeight = value;
            break;
        case EXPORT_QUALITY_DPI:
            scale = static_cast<double>(value) / Util::DPI_NORMALIZATION_FACTOR;
            pixelWidth = static_cast<int>(std::round(width * scale));
            pixelHeight = static_cast<int>(std::round(height * scale));
            break;
    }
    return {cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixelWidth, pixelHeight), scale};
}

cairo_status_t PngExportFormat::writeSurface(cairo_surface_t* surface, const fs::path& file) const {
    return cairo_surface_write_to_png(surface, char_cast(file.u8string().c_str()));
}

void PngExportFormat::renderPdfPage(XojPdfPage& page, cairo_t* cr) const { page.render(cr); }

}  // namespace xoj::exporting
