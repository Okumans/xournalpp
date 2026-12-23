/*
 * Xournal++
 *
 * Export to SVG
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "PageImageExportFormat.h"

namespace xoj::exporting {

class SvgExportFormat: public PageImageExportFormat {
public:
    const char* getId() const override { return "svg"; }
    const char* getName() const override { return "SVG"; }
    const xoj::FileType& getFileType() const override;
    ExportCapabilities getCapabilities() const override;

    PageSurface createSurface(double width, double height, const fs::path& file,
                              const RasterImageQualityParameter& quality) const override;
    void renderPdfPage(XojPdfPage& page, cairo_t* cr) const override;
};

}  // namespace xoj::exporting
