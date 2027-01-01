#include "BackgroundPdf.h"

#include <system_error>  // for error_code

#include <glib.h>  // for g_warning

#include "model/Document.h"  // for Document
#include "util/PathUtil.h"   // for hasPdfFileExt, toDisplayName
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for _, FS, _F

namespace xoj::exporting {

std::string refusalToWrite(const Document& doc, const fs::path& target) {
    try {
        if (!fs::exists(target)) {
            return {};
        }
        for (const auto& file: doc.getNeededFiles()) {
            if (fs::exists(file) && fs::equivalent(target, file)) {
                return Util::hasPdfFileExt(file) ?
                               _("Do not overwrite the background PDF! This will cause errors!") :
                               FS(_F("The picture \"{1}\" is the background of a page. Choose another name.") %
                                  Util::toDisplayName(file.filename()));
            }
        }
    } catch (const fs::filesystem_error& fe) {
        g_warning("%s", fe.what());
        return std::string(_("The check for overwriting the background failed with:\n")) + fe.what();
    }
    return {};
}

std::string refusalToExport(const Document& doc, const fs::path& target) {
    const fs::path own = doc.getFilepath();
    std::error_code ec;
    // Also through a link, and whatever its ending is
    if (!own.empty() && fs::equivalent(target, own, ec) && !ec) {
        return _("This is the notebook itself. Choose another name.");
    }
    return refusalToWrite(doc, target);
}

fs::path sourceAmong(const Document& doc, const std::vector<fs::path>& targets) {
    for (const auto& target: targets) {
        for (const fs::path& source: {doc.getMadeFrom(), doc.getPdfFilepath()}) {
            std::error_code ec;
            if (!source.empty() && fs::equivalent(target, source, ec) && !ec && refusalToExport(doc, target).empty()) {
                return target;
            }
        }
    }
    return {};
}

}  // namespace xoj::exporting
