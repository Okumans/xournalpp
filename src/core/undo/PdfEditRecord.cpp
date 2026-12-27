#include "PdfEditRecord.h"

#include <memory>       // for make_shared
#include <string_view>  // for string_view
#include <utility>      // for move

#include "model/Document.h"  // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "util/i18n.h"       // for _

using xoj::pdf::PdfBytes;
using xoj::util::BytesDelta;

namespace {
std::string_view view(const PdfBytes& bytes) { return bytes ? std::string_view(*bytes) : std::string_view(); }
}  // namespace

auto PdfEditRecord::perform(const DocumentWrite& write, const PdfBytes& edited, std::string& errorMessage)
        -> std::optional<PdfEditRecord> {
    Document& doc = write.getDocument();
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

auto PdfEditRecord::restore(const DocumentWrite& write, const BytesDelta& delta, const Origin& origin,
                            std::string& errorMessage) -> bool {
    Document& doc = write.getDocument();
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

auto PdfEditRecord::undo(const DocumentWrite& write, std::string& errorMessage) const -> bool {
    return !this->edited || restore(write, this->toBefore, this->before, errorMessage);
}

auto PdfEditRecord::redo(const DocumentWrite& write, std::string& errorMessage) const -> bool {
    return !this->edited || restore(write, this->toAfter, this->after, errorMessage);
}
