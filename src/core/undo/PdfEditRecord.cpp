#include "PdfEditRecord.h"

#include <memory>       // for make_shared
#include <string_view>  // for string_view
#include <utility>      // for move

#include "model/Document.h"  // for Document
#include "util/i18n.h"       // for _

using xoj::pdf::PdfBytes;
using xoj::util::BytesDelta;

namespace {
std::string_view view(const PdfBytes& bytes) { return bytes ? std::string_view(*bytes) : std::string_view(); }
}  // namespace

auto PdfEditRecord::perform(Document& doc, const PdfBytes& edited, std::string& errorMessage)
        -> std::optional<PdfEditRecord> {
    const PdfBytes old = doc.getPdfBytes();
    PdfEditRecord res;
    res.edited = true;
    res.before = {doc.getPdfFilepath(), doc.isAttachPdf(), view(old).empty()};
    res.after = {res.before.empty ? fs::path{} : res.before.filepath, true, false};
    if (!doc.replacePdfBytes(edited, res.after.filepath, res.after.attached)) {
        errorMessage = doc.getLastErrorMsg();
        return std::nullopt;
    }
    res.toBefore = BytesDelta::between(view(edited), view(old));
    res.toAfter = BytesDelta::between(view(old), view(edited));
    return res;
}

auto PdfEditRecord::restore(Document& doc, const BytesDelta& delta, const Origin& origin, std::string& errorMessage)
        -> bool {
    auto bytes = delta.apply(view(doc.getPdfBytes()));
    if (!bytes) {
        errorMessage = _("The background PDF has been replaced in the meantime.");
        return false;
    }
    if (origin.empty) {
        doc.resetPdf();
        doc.setPdfAttributes(origin.filepath, origin.attached);
        doc.updateIndexPageNumbers();
        return true;
    }
    if (!doc.replacePdfBytes(std::make_shared<const std::string>(std::move(*bytes)), origin.filepath,
                             origin.attached)) {
        errorMessage = doc.getLastErrorMsg();
        return false;
    }
    return true;
}

auto PdfEditRecord::undo(Document& doc, std::string& errorMessage) const -> bool {
    return !this->edited || restore(doc, this->toBefore, this->before, errorMessage);
}

auto PdfEditRecord::redo(Document& doc, std::string& errorMessage) const -> bool {
    return !this->edited || restore(doc, this->toAfter, this->after, errorMessage);
}
