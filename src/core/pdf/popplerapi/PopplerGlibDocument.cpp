#include "PopplerGlibDocument.h"

#include <memory>    // for make_shared, unique_ptr
#include <optional>  // for optional

#include <gio/gio.h>           // for g_memory_input_stream_new_from_bytes
#include <poppler-document.h>  // for poppler_document_get_n_...

#include "util/PathUtil.h"  // for toUri

#include "PopplerGlibPage.h"                  // for PopplerGlibPage
#include "PopplerGlibPageBookmarkIterator.h"  // for PopplerGlibPageBookmark...
#include "PopplerPageRotation.h"              // for rememberPdfSource
#include "filesystem.h"                       // for path

class XojPdfBookmarkIterator;

using std::string;

namespace {
PopplerDocument* loadFromBytes(const std::shared_ptr<const std::string>& data, const string& password, GError** error) {
    // The bytes object, and through it the poppler document, shares the ownership of the data
    auto* owner = new std::shared_ptr<const std::string>(data);
    GBytes* bytes = g_bytes_new_with_free_func(
            data->data(), data->size(), [](gpointer d) { delete static_cast<std::shared_ptr<const std::string>*>(d); },
            owner);
    // Poppler 24.02 (Ubuntu 24.04) crashes if poppler_document_new_from_bytes() gets a password, even an empty one,
    // which does not open the document. Without a password it is safe.
    GError* first = nullptr;
    PopplerDocument* doc = poppler_document_new_from_bytes(bytes, nullptr, &first);
    if (!doc && !password.empty() && g_error_matches(first, POPPLER_ERROR, POPPLER_ERROR_ENCRYPTED)) {
        g_clear_error(&first);
        GInputStream* stream = g_memory_input_stream_new_from_bytes(bytes);
        doc = poppler_document_new_from_stream(stream, static_cast<goffset>(data->size()), password.c_str(), nullptr,
                                               error);
        g_object_unref(stream);  // a reference is now held by the document
    } else if (!doc) {
        g_propagate_error(error, first);
    }
    g_bytes_unref(bytes);  // a reference is now held by the document
    return doc;
}
}  // namespace

PopplerGlibDocument::PopplerGlibDocument(): mutex(std::make_shared<std::mutex>()) {}

PopplerGlibDocument::PopplerGlibDocument(const PopplerGlibDocument& doc):
        document(doc.document), pageCount(doc.pageCount), mutex(doc.mutex) {
    if (document) {
        std::lock_guard guard(*mutex);
        g_object_ref(document);
    }
}

PopplerGlibDocument::~PopplerGlibDocument() {
    if (document) {
        std::lock_guard guard(*mutex);
        g_object_unref(document);
        document = nullptr;
    }
}

auto PopplerGlibDocument::clone() const -> std::unique_ptr<XojPdfDocumentInterface> {
    return std::make_unique<PopplerGlibDocument>(*this);
}

void PopplerGlibDocument::assign(XojPdfDocumentInterface* doc) {
    auto* popplerdoc = dynamic_cast<PopplerGlibDocument*>(doc);
    if (!popplerdoc || this == popplerdoc) {
        return;
    }
    if (document) {
        std::lock_guard guard(*mutex);
        g_object_unref(document);
        document = nullptr;
    }

    mutex = popplerdoc->mutex;
    pageCount = popplerdoc->pageCount;
    {
        std::lock_guard guard(*mutex);
        document = popplerdoc->document;
        if (document) {
            g_object_ref(document);
        }
    }
}

auto PopplerGlibDocument::equals(XojPdfDocumentInterface* doc) const -> bool {
    auto* popplerdoc = dynamic_cast<PopplerGlibDocument*>(doc);
    if (!popplerdoc) {
        return false;
    }
    std::lock_guard guard(*mutex);
    return document == popplerdoc->document;
}

auto PopplerGlibDocument::save(fs::path const& file, GError** error) const -> bool {
    std::lock_guard guard(*mutex);
    if (document == nullptr) {
        return false;
    }

    auto uri = Util::toUri(file);
    if (!uri) {
        return false;
    }
    return poppler_document_save(document, uri->c_str(), error);
}

auto PopplerGlibDocument::replaceBy(PopplerDocument* loaded) -> bool {
    if (!loaded) {
        return false;  // keep what we have
    }
    if (document) {
        g_object_unref(document);
    }
    document = loaded;
    pageCount = static_cast<size_t>(poppler_document_get_n_pages(document));
    return true;
}

auto PopplerGlibDocument::load(fs::path const& file, string password, GError** error) -> bool {
    auto uri = Util::toUri(file);
    if (!uri) {
        return false;
    }

    std::lock_guard guard(*mutex);
    if (!replaceBy(poppler_document_new_from_file(uri->c_str(), password.c_str(), error))) {
        return false;
    }
    xoj::popplerapi::rememberPdfSource(document, nullptr, file, std::move(password));
    return true;
}

auto PopplerGlibDocument::load(std::unique_ptr<std::string> data, string password, GError** error) -> bool {
    return load(std::shared_ptr<const std::string>(std::move(data)), std::move(password), error);
}

auto PopplerGlibDocument::load(std::shared_ptr<const std::string> data, string password, GError** error) -> bool {
    if (!data) {
        return false;
    }

    std::lock_guard guard(*mutex);
    if (!replaceBy(loadFromBytes(data, password, error))) {
        return false;
    }
    xoj::popplerapi::rememberPdfSource(document, std::move(data), {}, std::move(password));
    return true;
}

auto PopplerGlibDocument::isLoaded() const -> bool {
    std::lock_guard guard(*mutex);
    return this->document != nullptr;
}

void PopplerGlibDocument::reset() {
    std::lock_guard guard(*mutex);
    pageCount = 0;
    if (document) {
        g_object_unref(document);
        document = nullptr;
    }
}

auto PopplerGlibDocument::getPage(size_t page) const -> XojPdfPageSPtr {
    std::lock_guard guard(*mutex);
    if (document == nullptr) {
        return nullptr;
    }

    PopplerPage* pg = poppler_document_get_page(document, int(page));
    if (pg == nullptr) {
        return nullptr;
    }
    XojPdfPageSPtr pageptr = std::make_shared<PopplerGlibPage>(pg, document, mutex, true);
    g_object_unref(pg);

    return pageptr;
}

auto PopplerGlibDocument::getPageCount() const -> size_t { return pageCount; }

auto PopplerGlibDocument::getContentsIter() const -> XojPdfBookmarkIterator* {
    std::lock_guard guard(*mutex);
    if (document == nullptr) {
        return nullptr;
    }

    PopplerIndexIter* iter = poppler_index_iter_new(document);

    if (iter == nullptr) {
        return nullptr;
    }

    return new PopplerGlibPageBookmarkIterator(iter, document, mutex, true);
}
