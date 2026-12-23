#include "SvgExportFormat.h"

#include <cairo-svg.h>  // for cairo_svg_surface_create

#include "gui/dialog/FileChooserFiltersHelper.h"  // for FileTypes
#include "pdf/base/XojPdfPage.h"                  // for XojPdfPage
#include "util/StringUtils.h"                     // for char_cast

namespace xoj::exporting {

const xoj::FileType& SvgExportFormat::getFileType() const { return xoj::FileTypes::SVG; }

ExportCapabilities SvgExportFormat::getCapabilities() const { return {.pageRanges = true}; }

auto SvgExportFormat::createSurface(double width, double height, const fs::path& file,
                                    const RasterImageQualityParameter&) const -> PageSurface {
    cairo_surface_t* surface = cairo_svg_surface_create(char_cast(file.u8string().c_str()), width, height);
    cairo_svg_surface_restrict_to_version(surface, CAIRO_SVG_VERSION_1_2);
    return {surface, 1.0};
}

void SvgExportFormat::renderPdfPage(XojPdfPage& page, cairo_t* cr) const { page.renderForPrinting(cr); }

}  // namespace xoj::exporting
