/*
 * Xournal++
 *
 * Export to one image file per page
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "control/jobs/ExportParameters.h"  // for RasterImageQualityParameter

#include "ExportFormat.h"

class XojPdfPage;

namespace xoj::exporting {

/// The base of the formats that write every page to an image of its own, raster or vector
class PageImageExportFormat: public ExportFormat {
public:
    std::string run(Control* control, const OutputSource& source, const fs::path& target,
                    const ExportParameters& parameters, ProgressListener& listener) const override;
    std::vector<fs::path> getOutputFiles(const OutputSource& source, const fs::path& target,
                                         const ExportParameters& parameters) const override;

    /// The image of one page, and the factor from page units to units of the image
    struct PageSurface {
        cairo_surface_t* surface;
        double scale;
    };
    /**
     * @param width, height The size of the page
     * @param file Where the image is written
     */
    virtual PageSurface createSurface(double width, double height, const fs::path& file,
                                      const RasterImageQualityParameter& quality) const = 0;
    /// Writes a finished page, unless the surface does that itself
    virtual cairo_status_t writeSurface(cairo_surface_t*, const fs::path&) const { return CAIRO_STATUS_SUCCESS; }
    /// Draws the PDF background of a page
    virtual void renderPdfPage(XojPdfPage& page, cairo_t* cr) const = 0;
};

}  // namespace xoj::exporting
