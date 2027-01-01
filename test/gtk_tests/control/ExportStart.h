/*
 * Xournal++
 *
 * Starts an export as the window does, without the questions
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <string_view>
#include <utility>

#include "control/Control.h"
#include "control/jobs/ExportParameters.h"
#include "model/Document.h"

#include "filesystem.h"

namespace xoj::test {

/// The whole notebook as the format of this id, with what the dialog offers at first
inline std::unique_ptr<ExportParameters> exportParameters(Control* control, std::string_view id) {
    auto parameters = std::make_unique<ExportParameters>();
    parameters->format = control->getExports().getFormats().find(id);
    parameters->backgroundType = EXPORT_BACKGROUND_ALL;
    parameters->pdfExportBackend = PdfExportBackend::DEFAULT;
    parameters->pageRanges = {{0, control->getDocument()->getPageCount() - 1}};
    return parameters;
}

/// Returns once the export is queued: getExports().isRunning() until it has ended
inline void startExport(Control* control, fs::path target, std::unique_ptr<ExportParameters> parameters) {
    control->getExports().start(control->handToOutput(), std::move(target), std::move(parameters));
}

inline void startPdfExport(Control* control, fs::path target) {
    startExport(control, std::move(target), exportParameters(control, "pdf"));
}

}  // namespace xoj::test
