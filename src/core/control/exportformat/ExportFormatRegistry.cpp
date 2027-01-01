#include "ExportFormatRegistry.h"

#include <algorithm>  // for find
#include <utility>    // for move

#include "LegacyXoppExportFormat.h"
#include "PdfExportFormat.h"
#include "PngExportFormat.h"
#include "SvgExportFormat.h"
#include "XojExportFormat.h"

namespace xoj::exporting {

ExportFormatRegistry::ExportFormatRegistry() {
    state->formats = {std::make_shared<PdfExportFormat>(), std::make_shared<PngExportFormat>(),
                      std::make_shared<SvgExportFormat>(), std::make_shared<XojExportFormat>(),
                      std::make_shared<LegacyXoppExportFormat>()};
}

xoj::util::Registration ExportFormatRegistry::add(std::shared_ptr<const ExportFormat> format) {
    if (!format || find(format->getId())) {
        return {};
    }
    state->formats.push_back(format);
    return xoj::util::Registration(
            [weak = std::weak_ptr<State>(state), format = std::weak_ptr<const ExportFormat>(format)]() {
                const auto state = weak.lock();
                const auto gone = format.lock();
                if (!state || !gone) {
                    return;
                }
                state->removed.tell(*gone);
                auto& formats = state->formats;
                formats.erase(std::remove(formats.begin(), formats.end(), gone), formats.end());
            });
}

std::shared_ptr<const ExportFormat> ExportFormatRegistry::find(std::string_view id) const {
    for (const auto& format: state->formats) {
        if (id == format->getId()) {
            return format;
        }
    }
    return nullptr;
}

xoj::util::Registration ExportFormatRegistry::listenRemoved(std::function<void(const ExportFormat&)> removed) {
    return state->removed.add(std::move(removed));
}

}  // namespace xoj::exporting
