#include "ExportFormatRegistry.h"

#include <utility>  // for move

#include "PdfExportFormat.h"

namespace xoj::exporting {

void ExportFormatRegistry::add(std::unique_ptr<ExportFormat> format) { formats.emplace_back(std::move(format)); }

const ExportFormat* ExportFormatRegistry::find(std::string_view id) const {
    for (const auto& format: formats) {
        if (id == format->getId()) {
            return format.get();
        }
    }
    return nullptr;
}

ExportFormatRegistry ExportFormatRegistry::makeBuiltin() {
    ExportFormatRegistry registry;
    registry.add(std::make_unique<PdfExportFormat>());
    return registry;
}

const ExportFormatRegistry& ExportFormatRegistry::builtin() {
    static const ExportFormatRegistry registry = makeBuiltin();
    return registry;
}

const ExportFormat* portedFormat(::ExportFormat format) {
    switch (format) {
        case EXPORT_GRAPHICS_PDF:
            return ExportFormatRegistry::builtin().find("pdf");
        default:
            return nullptr;
    }
}

}  // namespace xoj::exporting
