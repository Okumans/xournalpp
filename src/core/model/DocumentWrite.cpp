#include "DocumentWrite.h"

#include <utility>  // for exchange, move

#include "util/Assert.h"  // for xoj_assert

#include "Document.h"  // for Document

DocumentWrite::DocumentWrite(Document& doc): DocumentWrite(doc, std::unique_lock(doc)) {}

DocumentWrite::DocumentWrite(Document& doc, std::unique_lock<Document> lock): doc(&doc), lock(std::move(lock)) {}

DocumentWrite::~DocumentWrite() = default;

DocumentWrite::DocumentWrite(DocumentWrite&& other) noexcept:
        doc(std::exchange(other.doc, nullptr)), lock(std::move(other.lock)) {}

DocumentWrite& DocumentWrite::operator=(DocumentWrite&& other) noexcept {
    this->lock = std::move(other.lock);
    this->doc = std::exchange(other.doc, nullptr);
    return *this;
}

auto DocumentWrite::unshared(Document& doc) -> DocumentWrite {
    xoj_assert(!doc.isShared());
    return {doc, std::unique_lock<Document>()};
}

auto DocumentWrite::getDocument() const -> Document& {
    xoj_assert(this->doc);
    return *this->doc;
}

auto DocumentWrite::covers(const Document* doc) const -> bool { return this->doc && (!doc || doc == this->doc); }
