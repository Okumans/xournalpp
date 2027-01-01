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
    if (!own.empty()) {
        const std::string itself = _("This is the notebook itself. Choose another name.");
        std::error_code ec;
        // By name too: the notebook's file may be gone, or out of reach
        const auto plain = [&ec](const fs::path& path) { return fs::absolute(path, ec).lexically_normal(); };
        if (plain(target) == plain(own)) {
            return itself;
        }
        if (fs::exists(target, ec)) {
            // And by file: through a link, or a name which is written differently
            const bool there = fs::exists(own, ec);
            if (!ec && there && fs::equivalent(target, own, ec)) {
                return itself;
            }
            if (ec) {
                return _("Could not check whether this is the notebook itself. Choose a new name.");
            }
        }
    }
    return refusalToWrite(doc, target);
}

std::optional<ExportSource> sourceAmong(const Document& doc, const std::vector<fs::path>& targets) {
    const ExportSource sources[] = {
            {doc.getMadeFrom()}, {doc.getReadFrom(), false, doc.wasReadPartly()}, {doc.getPdfFilepath(), true}};
    for (const auto& target: targets) {
        for (const ExportSource& source: sources) {
            std::error_code ec;
            if (!source.file.empty() && fs::equivalent(target, source.file, ec) && !ec &&
                refusalToExport(doc, target).empty()) {
                return ExportSource{target, source.isOriginalPdf, source.readPartly};
            }
        }
    }
    return std::nullopt;
}

std::string refusalToReplaceSource(const ExportSource& source) {
    const std::string name = Util::toDisplayName(source.file.filename());
    return source.isOriginalPdf ?
                   FS(_F("\"{1}\" is the original PDF which you opened. It is not replaced without asking: choose "
                         "another name.") %
                      name) :
                   FS(_F("\"{1}\" is the file this notebook was made from. It is not replaced without asking: choose "
                         "another name.") %
                      name);
}

bool testExportTarget(const Document& doc, const fs::path& file, std::string& errorMsg) {
    try {
        if (file.empty()) {
            return false;
        }
        if (!fs::is_directory(file.parent_path())) {
            errorMsg = FS(_F("The folder \"{1}\" does not exist.") % Util::toDisplayName(file.parent_path()));
            return false;
        }
        errorMsg = refusalToExport(doc, file);
        return errorMsg.empty();
    } catch (const fs::filesystem_error& e) {
        errorMsg = FS(_F("Failed to resolve path with the following error:\n{1}") % e.what());
    }
    return false;
}

}  // namespace xoj::exporting
