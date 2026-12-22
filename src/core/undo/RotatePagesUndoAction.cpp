#include "RotatePagesUndoAction.h"

#include <algorithm>      // for any_of
#include <mutex>          // for unique_lock
#include <numbers>        // for pi
#include <unordered_map>  // for unordered_map
#include <utility>        // for move, swap

#include "control/Control.h"             // for Control
#include "model/Document.h"              // for Document
#include "model/DocumentChangeType.h"    // for DOCUMENT_CHANGE_PDF_UPDATED
#include "model/Element.h"               // for Element, ElementPtr
#include "model/Layer.h"                 // for Layer
#include "model/ShapeBinding.h"          // for rerouteBindings, LayerBindingTargets
#include "model/XojPage.h"               // for XojPage
#include "pdf/base/PdfDocumentEditor.h"  // for PdfDocumentEditor
#include "pdf/base/XojPdfPage.h"         // for XojPdfPage
#include "util/Util.h"                   // for npos
#include "util/i18n.h"                   // for _

using xoj::pdf::PdfDocumentEditor;
using xoj::pdf::PdfPageRotation;

namespace {
/// Rotates the annotations about the page, and swaps the page format as needed
void rotatePage(XojPage& page, int degreesCW) {
    const double width = page.getWidth();
    const double height = page.getHeight();

    // Rotating about the origin moves the page out of its place: (dx, dy) brings its top left corner back
    const double dx = degreesCW == 90 ? height : degreesCW == 180 ? width : 0.0;
    const double dy = degreesCW == 270 ? width : degreesCW == 180 ? height : 0.0;
    for (Layer* layer: page.getLayers()) {
        for (const ElementPtr& element: layer->getElements()) {
            element->rotate(0.0, 0.0, degreesCW * std::numbers::pi / 180.0);
            element->move(dx, dy);
        }
        const xoj::shape::LayerBindingTargets targets(*layer);
        xoj::shape::rerouteBindings(*layer, targets);
    }
    if (degreesCW != 180) {
        page.setSize(height, width);
    }
}
}  // namespace

RotatePagesUndoAction::RotatePagesUndoAction(std::vector<PageRef> pages, int degreesCW):
        UndoAction("RotatePagesUndoAction"), degreesCW(PdfDocumentEditor::normalizeDegrees(degreesCW)) {
    this->pages.reserve(pages.size());
    for (auto& page: pages) {
        RotatedPage entry;
        if (page->getBackgroundType().isImagePage()) {
            entry.originalImage = page->getBackgroundImage();
            entry.rotatedImage = entry.originalImage.rotated(this->degreesCW);
        }
        entry.page = std::move(page);
        this->pages.push_back(std::move(entry));
    }
}

auto RotatePagesUndoAction::undo(Control* control) -> bool { return apply(control, false); }

auto RotatePagesUndoAction::redo(Control* control) -> bool { return apply(control, true); }

auto RotatePagesUndoAction::getPages() -> std::vector<PageRef> {
    std::vector<PageRef> res;
    res.reserve(this->pages.size());
    for (const auto& entry: this->pages) {
        res.push_back(entry.page);
    }
    return res;
}

auto RotatePagesUndoAction::getErrorMessage() const -> const std::string& { return this->errorMessage; }

auto RotatePagesUndoAction::applyToPdf(Document& doc, bool forward) -> bool {
    std::unordered_map<size_t, size_t> users;  // How many pages show each PDF page
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        if (ConstPageRef page = doc.getPage(i); page->getBackgroundType().isPdfPage()) {
            users[page->getPdfPageNr()]++;
        }
    }

    const int degrees = PdfDocumentEditor::normalizeDegrees(forward ? this->degreesCW : -this->degreesCW);
    std::vector<PdfPageRotation> rotations;
    std::vector<RotatedPage*> toRotate;
    std::vector<std::pair<XojPage*, size_t>> newPageNumbers;
    for (auto& entry: this->pages) {
        if (!entry.page->getBackgroundType().isPdfPage()) {
            continue;
        }
        if (entry.originalPdfPage != entry.rotatedPdfPage) {
            // Both orientations are in the PDF already
            newPageNumbers.emplace_back(entry.page.get(), forward ? *entry.rotatedPdfPage : *entry.originalPdfPage);
            continue;
        }
        const size_t current = entry.page->getPdfPageNr();
        const bool shared = users[current] > 1;
        if (shared) {
            users[current]--;
        }
        rotations.push_back({current, degrees, shared});
        toRotate.push_back(&entry);
    }

    std::vector<std::pair<XojPage*, size_t>> oldPageNumbers;
    auto setPageNumber = [&](XojPage* page, size_t nr) {
        oldPageNumbers.emplace_back(page, page->getPdfPageNr());
        page->setBackgroundPdfPageNr(nr);
    };
    for (const auto& [page, nr]: newPageNumbers) {
        setPageNumber(page, nr);
    }

    if (rotations.empty()) {
        doc.updateIndexPageNumbers();
        return true;
    }

    auto edited = PdfDocumentEditor::rotatePages(doc.getPdfBytes(), rotations, doc.getPassword());
    for (size_t i = 0; i < edited.pages.size() && edited; ++i) {
        setPageNumber(toRotate[i]->page.get(), edited.pages[i]);
    }
    if (!edited || !doc.replacePdfBytes(edited.bytes, doc.getPdfFilepath(), true)) {
        this->errorMessage = edited ? doc.getLastErrorMsg() : edited.errorMessage;
        for (const auto& [page, nr]: oldPageNumbers) {
            page->setBackgroundPdfPageNr(nr);
        }
        return false;
    }
    for (size_t i = 0; i < toRotate.size(); ++i) {
        auto& entry = *toRotate[i];
        const size_t before = rotations[i].page;
        const size_t after = edited.pages[i];
        entry.originalPdfPage = forward ? before : after;
        entry.rotatedPdfPage = forward ? after : before;
    }
    return true;
}

auto RotatePagesUndoAction::apply(Control* control, bool forward) -> bool {
    control->clearSelectionEndText();

    Document* doc = control->getDocument();
    std::vector<size_t> pageNumbers;
    bool hasPdfPages = false;
    {
        std::unique_lock<Document> lock(*doc);
        for (const auto& entry: this->pages) {
            const size_t nr = doc->indexOf(entry.page);
            if (nr == npos) {
                return false;
            }
            pageNumbers.push_back(nr);
            hasPdfPages = hasPdfPages || entry.page->getBackgroundType().isPdfPage();
        }
        if (hasPdfPages && !applyToPdf(*doc, forward)) {
            return false;
        }
        for (auto& entry: this->pages) {
            if (entry.page->getBackgroundType().isImagePage()) {
                entry.page->setBackgroundImage(forward ? entry.rotatedImage : entry.originalImage);
            }
            rotatePage(*entry.page, PdfDocumentEditor::normalizeDegrees(forward ? this->degreesCW : -this->degreesCW));
        }
    }

    if (hasPdfPages) {
        control->fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    }
    for (size_t nr: pageNumbers) {
        control->firePageSizeChanged(nr);
    }
    this->undone = !forward;
    return true;
}

auto RotatePagesUndoAction::getText() -> std::string {
    return this->pages.size() > 1 ? _("Rotate pages") : _("Rotate page");
}
