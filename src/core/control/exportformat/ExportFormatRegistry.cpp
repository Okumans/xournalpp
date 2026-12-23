#include "ExportFormatRegistry.h"

#include <utility>  // for move

#include "LegacyXoppExportFormat.h"
#include "PdfExportFormat.h"
#include "PngExportFormat.h"
#include "SvgExportFormat.h"
#include "XojExportFormat.h"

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
    registry.add(std::make_unique<PngExportFormat>());
    registry.add(std::make_unique<SvgExportFormat>());
    registry.add(std::make_unique<XojExportFormat>());
    registry.add(std::make_unique<LegacyXoppExportFormat>());
    return registry;
}

const ExportFormatRegistry& ExportFormatRegistry::builtin() {
    static const ExportFormatRegistry registry = makeBuiltin();
    return registry;
}

}  // namespace xoj::exporting
