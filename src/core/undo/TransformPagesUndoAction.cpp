#include "TransformPagesUndoAction.h"

#include <algorithm>      // for any_of, all_of
#include <numbers>        // for pi
#include <unordered_map>  // for unordered_map
#include <utility>        // for move

#include "control/Control.h"             // for Control
#include "model/Document.h"              // for Document
#include "model/DocumentChangeType.h"    // for DOCUMENT_CHANGE_PDF_UPDATED
#include "model/DocumentWrite.h"         // for DocumentWrite
#include "model/Layer.h"                 // for Layer
#include "model/ShapeBinding.h"          // for rerouteBindings, LayerBindingTargets
#include "model/XojPage.h"               // for XojPage
#include "pdf/base/PdfDocumentEditor.h"  // for PdfDocumentEditor
#include "util/Util.h"                   // for npos
#include "util/i18n.h"                   // for _

using xoj::PageSize;
using xoj::pdf::PdfDocumentEditor;
using xoj::pdf::PdfPageTransform;

TransformPagesUndoAction::TransformPagesUndoAction(const std::vector<PageRef>& pages, const xoj::PageChange& change):
        UndoAction("TransformPagesUndoAction"), withAnnotations(change.annotations) {
    this->pages.reserve(pages.size());
    for (const auto& page: pages) {
        const PageSize size{page->getWidth(), page->getHeight()};
        if (auto transform = change.forPage(size); !transform.isIdentityFor(size)) {
            this->pages.push_back({page, transform, size});
        }
    }
}

auto TransformPagesUndoAction::takeBack(const DocumentWrite& write) -> bool { return apply(write, false); }

auto TransformPagesUndoAction::repeat(const DocumentWrite& write) -> bool { return apply(write, true); }

void TransformPagesUndoAction::tell(Control* control) {
    if (this->pdfChanged) {
        control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    }
    for (size_t nr: this->resized) {
        control->firePageSizeChanged(nr);
    }
}

auto TransformPagesUndoAction::getPages() -> std::vector<PageRef> {
    std::vector<PageRef> res;
    res.reserve(this->pages.size());
    for (const auto& entry: this->pages) {
        res.push_back(entry.page);
    }
    return res;
}

auto TransformPagesUndoAction::empty() const -> bool { return this->pages.empty(); }

auto TransformPagesUndoAction::getErrorMessage() const -> const std::string& { return this->errorMessage; }

auto TransformPagesUndoAction::editPdf(const DocumentWrite& write) -> bool {
    const Document& doc = write.getDocument();
    std::unordered_map<size_t, size_t> users;  // How many pages show each PDF page
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        if (ConstPageRef page = doc.getPage(i); page->getBackgroundType().isPdfPage()) {
            users[page->getPdfPageNr()]++;
        }
    }

    std::vector<PdfPageTransform> transforms;
    std::vector<Entry*> entries;
    for (auto& entry: this->pages) {
        if (!entry.page->getBackgroundType().isPdfPage()) {
            continue;
        }
        const size_t current = entry.page->getPdfPageNr();
        const bool shared = users[current] > 1;
        if (shared) {
            users[current]--;
        }
        entry.originalPdfPage = current;
        transforms.push_back({current, entry.transform, shared});
        entries.push_back(&entry);
    }
    if (entries.empty()) {
        return true;
    }

    const auto edited = PdfDocumentEditor::transformPages(doc.getPdfBytes(), transforms, doc.getPassword());
    if (!edited) {
        this->errorMessage = edited.errorMessage;
        return false;
    }
    auto record = PdfEditRecord::perform(write, edited.bytes, this->errorMessage);
    if (!record) {
        return false;
    }
    this->pdfEdit = std::move(*record);
    for (size_t i = 0; i < entries.size(); ++i) {
        entries[i]->newPdfPage = edited.pages[i];
    }
    return true;
}

void TransformPagesUndoAction::transformAnnotations(Entry& entry) {
    const auto& t = entry.transform;
    const bool remember = entry.annotations.empty();
    for (Layer* layer: entry.page->getLayers()) {
        for (const ElementPtr& element: layer->getElements()) {
            if (remember) {
                entry.annotations.emplace_back(element.get(), element->rememberGeometry());
            }
            if (t.degreesCW != 0) {
                element->rotate(0.0, 0.0, t.degreesCW * std::numbers::pi / 180.0);
            }
            if (t.scale != 1.0) {
                element->scaleWithPage(t.scale);
            }
            element->move(t.shift.x, t.shift.y);
        }
        const xoj::shape::LayerBindingTargets targets(*layer);
        xoj::shape::rerouteBindings(*layer, targets);
    }
}

auto TransformPagesUndoAction::apply(const DocumentWrite& write, bool forward) -> bool {
    this->pdfChanged = false;
    this->resized.clear();

    Document* doc = &write.getDocument();
    std::vector<size_t> pageNumbers;
    bool hasPdfPages = false;
    std::unordered_map<const XojPage*, size_t> numbers;
    for (size_t i = 0; i < doc->getPageCount(); ++i) {
        numbers.emplace(doc->getPage(i).get(), i);
    }
    for (const auto& entry: this->pages) {
        const auto nr = numbers.find(entry.page.get());
        if (nr == numbers.end()) {
            return false;
        }
        pageNumbers.push_back(nr->second);
        hasPdfPages = hasPdfPages || entry.page->getBackgroundType().isPdfPage();
    }

    if (hasPdfPages && !(!this->performed ? editPdf(write) :
                         forward          ? this->pdfEdit.redo(write, this->errorMessage) :
                                            this->pdfEdit.undo(write, this->errorMessage))) {
        return false;
    }

    for (auto& entry: this->pages) {
        XojPage& page = *entry.page;
        if (const auto type = page.getBackgroundType(); type.isPdfPage()) {
            page.setBackgroundPdfPageNr(write, forward ? entry.newPdfPage : entry.originalPdfPage);
        } else if (type.isImagePage()) {
            if (!this->performed) {
                entry.originalImage = page.getBackgroundImage();
                entry.newImage = entry.originalImage.transformed(entry.transform, entry.originalSize);
            }
            page.setBackgroundImage(write, forward ? entry.newImage : entry.originalImage);
        }
        if (this->withAnnotations && !entry.transform.keepsContent()) {
            if (forward) {
                transformAnnotations(entry);
            } else {
                for (const auto& [element, geometry]: entry.annotations) {
                    geometry->restore(*element);
                }
            }
        }
        const PageSize size = forward ? entry.transform.size : entry.originalSize;
        page.setSize(write, size.width, size.height);
    }
    if (hasPdfPages) {
        doc->updateIndexPageNumbers();
    }
    this->performed = true;

    this->pdfChanged = hasPdfPages;
    this->resized = std::move(pageNumbers);
    return true;
}

auto TransformPagesUndoAction::getText() -> std::string {
    const bool several = this->pages.size() > 1;
    const bool turns = std::any_of(this->pages.begin(), this->pages.end(),
                                   [](const Entry& e) { return e.transform.degreesCW != 0; });
    const bool resizes = std::any_of(this->pages.begin(), this->pages.end(), [](const Entry& e) {
        return !xoj::nearlyEqual(e.transform.size, xoj::turned(e.originalSize, e.transform.degreesCW));
    });
    if (turns && resizes) {
        return several ? _("Resize and rotate pages") : _("Resize and rotate page");
    }
    if (turns) {
        return several ? _("Rotate pages") : _("Rotate page");
    }
    return several ? _("Resize pages") : _("Resize page");
}
