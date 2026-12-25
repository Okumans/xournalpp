#include "FormulaPdf.h"

#include <utility>  // for move

using xoj::util::GObjectSPtr;

FormulaPdf::FormulaPdf(GObjectSPtr<PopplerDocument> document): document(std::move(document)) {
    GObjectSPtr<PopplerPage> page(poppler_document_get_page(this->document.get(), 0), xoj::util::adopt);
    if (page) {
        poppler_page_get_size(page.get(), &size.width, &size.height);
    }
}

auto FormulaPdf::load(GBytes* data, GError** err) -> std::shared_ptr<const FormulaPdf> {
    GObjectSPtr<PopplerDocument> document(poppler_document_new_from_bytes(data, nullptr, err), xoj::util::adopt);
    if (!document || poppler_document_get_n_pages(document.get()) < 1) {
        return nullptr;
    }
    return std::shared_ptr<const FormulaPdf>(new FormulaPdf(std::move(document)));
}

void FormulaPdf::render(cairo_t* cr, bool forPrinting) const {
    std::lock_guard lock(mutex);
    GObjectSPtr<PopplerPage> page(poppler_document_get_page(document.get(), 0), xoj::util::adopt);
    if (!page) {
        return;
    }
    if (forPrinting) {
        poppler_page_render_for_printing(page.get(), cr);
    } else {
        poppler_page_render(page.get(), cr);
    }
}
