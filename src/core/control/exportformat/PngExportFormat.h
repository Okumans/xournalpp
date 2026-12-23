/*
 * Xournal++
 *
 * Export to PNG
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "PageImageExportFormat.h"

namespace xoj::exporting {

class PngExportFormat: public PageImageExportFormat {
public:
    const char* getId() const override { return "png"; }
    const char* getName() const override { return "PNG"; }
    const xoj::FileType& getFileType() const override;
    ExportCapabilities getCapabilities() const override;

    PageSurface createSurface(double width, double height, const fs::path& file,
                              const RasterImageQualityParameter& quality) const override;
    cairo_status_t writeSurface(cairo_surface_t* surface, const fs::path& file) const override;
    void renderPdfPage(XojPdfPage& page, cairo_t* cr) const override;
};

}  // namespace xoj::exporting
