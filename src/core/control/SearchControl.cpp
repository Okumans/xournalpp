#include "SearchControl.h"

#include <memory>        // for __shared_ptr_access
#include <shared_mutex>  // for shared_lock
#include <vector>        // for vector

#include "model/Document.h"                  // for Document
#include "model/Element.h"                   // for Element
#include "model/Layer.h"                     // for Layer
#include "model/XojPage.h"                   // for XojPage
#include "model/kinds/ElementKind.h"         // for kindOf
#include "view/overlays/SearchResultView.h"  // for SEARCH_CHANGED_NOTIFICATION

SearchControl::SearchControl(const PageRef& page, Document* doc):
        page(page), doc(doc), viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::SearchResultView>>()) {}

SearchControl::~SearchControl() = default;

void SearchControl::forget() {
    this->stale = true;
    if (!this->results.empty()) {
        this->results.clear();
        this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
    }
}

bool SearchControl::refresh() {
    if (this->currentText.empty()) {
        return false;
    }
    find();
    this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
    return true;
}

void SearchControl::find() {
    this->stale = false;
    this->results.clear();
    this->searchedPdfPage = this->page->getPdfPageNr();

    // Asked for every time: the document is replaced when its pages are turned or resized
    if (this->searchedPdfPage != npos) {
        std::shared_lock lock(*this->doc);
        if (XojPdfPageSPtr pdf = this->doc->getPdfPage(this->searchedPdfPage)) {
            lock.unlock();
            this->results = pdf->findText(this->currentText);
        }
    }

    for (Layer* l: this->page->getLayers()) {
        if (!l->isVisible()) {
            continue;
        }

        for (auto&& e: l->getElementsView()) {
            const auto found = xoj::kinds::kindOf(*e).findText(*e, this->currentText);
            this->results.insert(this->results.end(), found.begin(), found.end());
        }
    }
}

auto SearchControl::search(const std::string& text, size_t index, size_t* occurrences, XojPdfRectangle* matchRect)
        -> bool {
    this->highlighted = 0;
    if (text.empty()) {
        this->currentText.clear();
        if (!this->results.empty()) {
            this->results.clear();
            this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
        }
        return true;
    }

    if (this->stale || text != this->currentText || this->page->getPdfPageNr() != this->searchedPdfPage) {
        this->currentText = text;
        find();
    }

    this->viewPool->dispatch(xoj::view::SearchResultView::SEARCH_CHANGED_NOTIFICATION);
    if (occurrences) {
        *occurrences = this->results.size();
    }
    bool found;
    if (index - 1 >= this->results.size()) {
        if (matchRect) {
            *matchRect = XojPdfRectangle(0, 0, 0, 0);
        }
        found = false;
    } else {
        if (matchRect) {
            this->highlighted = index;
            *matchRect = this->results[index - 1];
        }
        found = true;
    }
    return found;
}
