/*
 * Xournal++
 *
 * Export to PDF
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "ExportFormat.h"

namespace xoj::exporting {

class PdfExportFormat: public ExportFormat {
public:
    const char* getId() const override { return "pdf"; }
    const char* getName() const override { return "PDF"; }
    const xoj::FileType& getFileType() const override;
    ExportCapabilities getCapabilities() const override;
    std::string run(Control* control, const OutputSource& source, const fs::path& target,
                    const ExportParameters& parameters, ProgressListener& listener) const override;
};

}  // namespace xoj::exporting
