#include "BackgroundPdf.h"

#include <glib.h>  // for g_warning

#include "model/Document.h"  // for Document
#include "util/i18n.h"       // for _

namespace xoj::exporting {

/// Whether the file is stored next to a notebook as a part of it: "<notebook>.xoj.bg.pdf" or "<notebook>.xopp.bg.pdf"
static bool isAttachmentFile(const fs::path& pdf) {
    const fs::path notebook = pdf.stem().stem();  // Without ".bg.pdf"
    return notebook.extension() == ".xoj" || notebook.extension() == ".xopp";
}

bool isNeededBackgroundPdf(const Document& doc, const fs::path& target) {
    const fs::path pdf = doc.getPdfFilepath();
    const auto bytes = doc.getPdfBytes();
    if (doc.isAttachPdf() && bytes && !bytes->empty() && !isAttachmentFile(pdf)) {
        return false;  // The notebook has its own copy
    }
    return !pdf.empty() && fs::exists(pdf) && fs::weakly_canonical(target) == fs::weakly_canonical(pdf);
}

std::string refusalToWrite(const Document& doc, const fs::path& target) {
    try {
        if (isNeededBackgroundPdf(doc, target)) {
            return _("Do not overwrite the background PDF! This will cause errors!");
        }
    } catch (const fs::filesystem_error& fe) {
        g_warning("%s", fe.what());
        return std::string(_("The check for overwriting the background failed with:\n")) + fe.what();
    }
    return {};
}

}  // namespace xoj::exporting
