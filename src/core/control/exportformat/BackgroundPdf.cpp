#include "BackgroundPdf.h"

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

}  // namespace xoj::exporting
