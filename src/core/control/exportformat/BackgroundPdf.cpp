#include "BackgroundPdf.h"

#include "model/Document.h"  // for Document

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

}  // namespace xoj::exporting
