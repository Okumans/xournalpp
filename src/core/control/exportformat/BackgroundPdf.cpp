#include "BackgroundPdf.h"

#include "model/Document.h"  // for Document

namespace xoj::exporting {

bool isBackgroundPdfFile(const Document& doc, const fs::path& target) {
    const fs::path pdf = doc.getPdfFilepath();
    return !pdf.empty() && fs::exists(pdf) && fs::weakly_canonical(target) == fs::weakly_canonical(pdf);
}

}  // namespace xoj::exporting
