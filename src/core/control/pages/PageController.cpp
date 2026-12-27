/*
 * Xournal++
 *
 * The commands on whole pages: insert, duplicate, delete, move, turn and resize, size, background, PDF pages
 *
 * @license GNU GPLv2 or later
 */

#include "PageController.h"

#include <algorithm>      // for sort, unique, remove_if
#include <iterator>       // for back_inserter
#include <memory>         // for make_unique, make_shared
#include <mutex>          // for unique_lock
#include <shared_mutex>   // for shared_lock
#include <unordered_set>  // for unordered_set
#include <utility>        // for move

#include "model/Document.h"                 // for Document
#include "model/DocumentChangeType.h"       // for DOCUMENT_CHANGE_PDF_UPDATED
#include "model/DocumentHandler.h"          // for DocumentHandler
#include "model/Layer.h"                    // for Layer
#include "model/PageBackground.h"           // for PageBackground, PageType
#include "model/PageTransform.h"            // for PageChange
#include "model/ShapeIds.h"                 // for remapIds
#include "model/XojPage.h"                  // for XojPage
#include "pdf/base/PdfDocumentEditor.h"     // for PdfDocumentEditor
#include "pdf/base/XojPdfPage.h"            // for XojPdfPageSPtr
#include "undo/EditRecorder.h"              // for EditRecorder
#include "undo/GroupUndoAction.h"           // for GroupUndoAction
#include "undo/PdfEditUndoAction.h"         // for PdfEditUndoAction
#include "undo/TransformPagesUndoAction.h"  // for TransformPagesUndoAction
#include "undo/UndoRedoHandler.h"           // for UndoRedoHandler
#include "util/PlaceholderString.h"         // for PlaceholderString
#include "util/Util.h"                      // for npos
#include "util/i18n.h"                      // for _, FS, _F

#include "PageNavigation.h"  // for PageNavigation

using std::string;

/// A new page which shows this page of the document's PDF
static auto newPageOfPdf(size_t number, const XojPdfPage& pdf) -> PageRef {
    auto page = std::make_shared<XojPage>(pdf.getWidth(), pdf.getHeight());
    page->setBackground(PageBackground::ofPdfPage(number));
    return page;
}

PageController::PageController(Document& doc, UndoRedoHandler& undoRedo, DocumentHandler& events, PageNavigation& view):
        doc(doc), undoRedo(undoRedo), events(events), view(view) {
    registerListener(&events);
}

void PageController::startCommand(Selection selection) {
    view.finishInput();
    if (selection == Selection::ENDS) {
        view.endSelection();
    }
}

bool PageController::finishCommand(EditRecorder& edit, std::string text) {
    edit.tell();
    auto step = edit.finish(std::move(text));
    const bool changed = step != nullptr;
    undoRedo.addUndoAction(std::move(step));
    return changed;
}

void PageController::pageListChanged() { updatePageActions(); }

void PageController::pageSizeChanged(size_t page) { pageChanged(page); }

void PageController::pageChanged(size_t page) {
    if (page == view.currentPage()) {
        updateBackgroundSizeButton();
    }
}

auto PageController::selectedPages() const -> std::vector<size_t> {
    std::vector<size_t> selected = view.selectedPages();
    const size_t pageCount = doc.getPageCount();
    selected.erase(std::remove_if(selected.begin(), selected.end(),
                                  [pageCount](size_t idx) { return idx == npos || idx >= pageCount; }),
                   selected.end());
    std::sort(selected.begin(), selected.end());
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    if (selected.empty()) {
        const size_t cur = view.currentPage();
        if (cur != npos && cur < pageCount) {
            selected.push_back(cur);
        }
    }
    return selected;
}

void PageController::updatePageActions() {
    auto currentPage = view.currentPage();
    auto pageCount = doc.getPageCount();
    auto selected = selectedPages();
    view.setActionEnabled(Action::DELETE_PAGE, pageCount > 1 && selected.size() < pageCount);
    view.setActionEnabled(Action::MOVE_PAGE_TOWARDS_BEGINNING, !selected.empty() && selected.front() > 0);
    view.setActionEnabled(Action::MOVE_PAGE_TOWARDS_END, !selected.empty() && selected.back() + 1 < pageCount);

    view.setActionEnabled(Action::GOTO_FIRST, currentPage != 0);
    view.setActionEnabled(Action::GOTO_PREVIOUS, currentPage != 0);
    view.setActionEnabled(Action::GOTO_PREVIOUS_ANNOTATED_PAGE, currentPage != 0);
    view.setActionEnabled(Action::GOTO_PAGE, pageCount > 1);
    view.setActionEnabled(Action::GOTO_NEXT, currentPage < pageCount - 1);
    view.setActionEnabled(Action::GOTO_LAST, currentPage < pageCount - 1);
    view.setActionEnabled(Action::GOTO_NEXT_ANNOTATED_PAGE, currentPage < pageCount - 1);
}

void PageController::deletePages(const std::vector<size_t>& selected) {
    startCommand(Selection::STAYS);  // It ends if its page goes
    if (selected.empty() || selected.size() >= doc.getPageCount()) {
        return;  // One page is always left
    }

    EditRecorder edit(doc);
    edit.removePages(pagesAt(selected));
    finishCommand(edit, _("Page deleted"));
    showPage(std::min(selected.front(), doc.getPageCount() - 1));
}

bool PageController::deletePagesStayingPut(std::vector<size_t> pages) {
    std::sort(pages.begin(), pages.end());
    pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
    if (pages.empty()) {
        return true;
    }
    const size_t totalPages = doc.getPageCount();
    if (pages.back() >= totalPages || pages.size() >= totalPages) {
        return false;
    }

    startCommand(Selection::STAYS);
    const PageRef current = currentPage();
    EditRecorder edit(doc);
    edit.removePages(pagesAt(pages));
    finishCommand(edit, _("Page deleted"));

    const size_t kept = doc.indexOf(current);
    showPage(kept != npos ? kept : std::min(pages.front(), doc.getPageCount() - 1));
    return true;
}

void PageController::showPage(size_t page) {
    view.scrollToPage(page);
    view.selectPage(page);
    view.updatePageNumbers();  // Also if the current page has the number it had
}

void PageController::showAfterUndoRedo(const PageRef& page) {
    const size_t number = doc.indexOf(page);
    view.updateCursor();
    showPage(number != npos ? number : std::min(view.currentPage(), doc.getPageCount() - 1));
}

void PageController::duplicatePages(const std::vector<size_t>& selected) {
    startCommand(Selection::ENDS);

    std::vector<PageRef> copies = pagesAt(selected);
    if (copies.empty()) {
        return;
    }
    for (PageRef& page: copies) {
        page = std::make_shared<XojPage>(*page);
        for (Layer* l: page->getLayers()) {
            xoj::shape::remapIds(l->getElements());
        }
    }

    const size_t position = selected.back() + 1;
    EditRecorder edit(doc);
    edit.insertPages(copies, position);
    finishCommand(edit, _("Page inserted"));
    view.updateCursor();
    showPage(position);
}

void PageController::movePages(const std::vector<size_t>& pages, size_t insertBeforeIndex) {
    if (insertBeforeIndex > doc.getPageCount()) {
        return;
    }
    startCommand(Selection::STAYS);
    const PageRef activePage = currentPage();
    const std::vector<PageRef> moved = pagesAt(pages);
    EditRecorder edit(doc);
    edit.movePages(moved, insertBeforeIndex);
    if (finishCommand(edit, moved.size() > 1 ? _("Move pages") : _("Move page")) && activePage) {
        showPage(doc.indexOf(activePage));
    }
}

void PageController::movePagesTowardsBeginning(const std::vector<size_t>& selected) {
    if (selected.empty() || selected.front() == 0) {
        return;
    }
    movePages(selected, selected.front() - 1);
}

void PageController::movePagesTowardsEnd(const std::vector<size_t>& selected) {
    const size_t pageCount = doc.getPageCount();
    if (selected.empty() || selected.back() + 1 >= pageCount) {
        return;
    }
    movePages(selected, selected.back() + 2);
}

void PageController::rotatePages(const std::vector<size_t>& pageNumbers, int degreesCW) {
    xoj::PageChange change;
    change.degreesCW = degreesCW;
    transformPages(pageNumbers, change);
}

void PageController::transformPages(const std::vector<size_t>& pageNumbers, const xoj::PageChange& change) {
    startCommand(Selection::ENDS);
    {
        auto lock = std::unique_lock(doc);
        doc.ensurePdfBytesLoaded();
    }

    auto action = std::make_unique<TransformPagesUndoAction>(pagesAt(pageNumbers), change);
    if (action->empty()) {
        return;
    }
    const TransformPagesUndoAction& transformation = *action;
    UndoActionPtr step = std::move(action);
    if (!undoRedo.performAndAdd(step)) {
        view.showError(transformation.getErrorMessage());
    }
}

auto PageController::insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position)
        -> std::string {
    startCommand(Selection::ENDS);

    auto group = std::make_unique<GroupUndoAction>();
    EditRecorder edit(doc);
    {
        EditRecorder::Together together(edit);  // The pages show what is only in the new PDF
        const bool hasPdf = doc.ensurePdfBytesLoaded();
        if (!hasPdf) {
            // Pages that wait for a missing PDF would show the inserted one instead
            for (size_t i = 0; i < doc.getPageCount(); ++i) {
                if (doc.getPage(i)->getBackgroundType().isPdfPage()) {
                    return _("The background PDF of this document is missing. Locate it before inserting other PDF "
                             "pages.");
                }
            }
        }

        const auto edited =
                xoj::pdf::PdfDocumentEditor::appendPagesFromFile(doc.getPdfBytes(), file, pdfPages, doc.getPassword());
        if (!edited) {
            return edited.errorMessage;
        }
        std::string error;
        auto record = PdfEditRecord::perform(together.getWrite(), edited.bytes, error);
        if (!record) {
            return error;
        }
        group->addAction(std::make_unique<PdfEditUndoAction>(std::move(*record), _("Page inserted")));

        std::vector<PageRef> pages;
        for (const size_t pdfPage: edited.pages) {
            pages.push_back(newPageOfPdf(pdfPage, *doc.getPdfPage(pdfPage)));
        }
        position = std::min(position, doc.getPageCount());
        edit.insertPages(pages, position);
    }

    // The caches need the new PDF before the new pages come up
    events.fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    edit.tell();
    if (auto step = edit.finish(_("Page inserted"))) {
        group->addAction(std::move(step));
    }
    undoRedo.addUndoAction(std::move(group));
    view.updateCursor();
    showPage(position);
    return {};
}

void PageController::appendNewPdfPages() {
    startCommand(Selection::ENDS);
    size_t position = 0;
    std::vector<PageRef> pages;
    {
        auto lock = std::shared_lock(doc);
        position = doc.getPageCount();
        const size_t pdfPageCount = doc.getPdfPageCount();

        // Pages may have been moved or inserted in any order: the new ones come after the highest one shown anywhere
        size_t next = 0;
        for (size_t i = 0; i < position; ++i) {
            const auto page = doc.getPage(i);
            if (page->getBackgroundType().isPdfPage() && page->getPdfPageNr() < pdfPageCount) {
                next = std::max(next, page->getPdfPageNr() + 1);
            }
        }
        for (; next < pdfPageCount; ++next) {
            if (const XojPdfPageSPtr pdf = doc.getPdfPage(next)) {
                pages.push_back(newPageOfPdf(next, *pdf));
            } else {
                g_warning("PageController::appendNewPdfPages(): PDF page %zu cannot be read", next);
            }
        }
    }

    if (pages.empty()) {
        string msg = FS(_F("No pdf pages available to append. You may need to reopen the document first."));
        view.showError(msg);
        return;
    }
    EditRecorder edit(doc);
    edit.insertPages(pages, position);
    finishCommand(edit, _("Page inserted"));
    view.updateCursor();
    showPage(position);
}

void PageController::insertPage(const PageRef& page, size_t position, bool shouldScrollToPage) {
    EditRecorder edit(doc);
    edit.insertPages({page}, position);
    finishCommand(edit, _("Page inserted"));

    view.updateCursor();

    // make the inserted page fully visible (or at least as much from the top which fits on the screen),
    // and make the page appear selected
    if (shouldScrollToPage) {
        showPage(position);
    }
}

void PageController::updateBackgroundSizeButton() {
    // Update paper color button
    auto const& p = currentPage();
    if (!p) {
        return;
    }

    PageType bg = p->getBackgroundType();
    view.setActionEnabled(Action::PAPER_BACKGROUND_COLOR, !bg.isSpecial());
}

void PageController::insertPageOfPdf(size_t pdfPage, size_t position) {
    startCommand(Selection::ENDS);
    doc.lock_shared();
    XojPdfPageSPtr pdf = doc.getPdfPage(pdfPage);
    doc.unlock_shared();

    if (pdf) {
        insertPage(newPageOfPdf(pdfPage, *pdf), position);
    }
}

auto PageController::sizeOf(const PageBackground& background) const -> std::optional<xoj::PageSize> {
    if (background.type.isImagePage()) {
        if (const GdkPixbuf* pixbuf = background.image.getPixbuf()) {
            return xoj::PageSize{static_cast<double>(gdk_pixbuf_get_width(pixbuf)),
                                 static_cast<double>(gdk_pixbuf_get_height(pixbuf))};
        }
    } else if (background.type.isPdfPage() && background.pdfPage < doc.getPdfPageCount()) {
        if (const XojPdfPageSPtr pdf = doc.getPdfPage(background.pdfPage)) {
            return xoj::PageSize{pdf->getWidth(), pdf->getHeight()};
        }
    }
    return std::nullopt;
}

void PageController::setBackground(const std::vector<PageRef>& pages, const PageBackground& background) {
    startCommand(Selection::STAYS);
    const auto size = sizeOf(background);
    if (background.type.isSpecial() && !size) {
        g_warning("PageController::setBackground(): there is no such picture or PDF page");
        return;
    }
    EditRecorder edit(doc);
    {
        EditRecorder::Together together(edit);
        for (const PageRef& page: stillThere(pages)) {
            PageBackground own = background;
            own.color = page->getBackgroundColor();
            edit.setBackground(page, std::move(own), size.value_or(xoj::PageSize{page->getWidth(), page->getHeight()}));
        }
    }
    finishCommand(edit, _("Page background changed"));
}

void PageController::setBackgroundColor(const PageRef& page, Color color) {
    startCommand(Selection::STAYS);
    EditRecorder edit(doc);
    for (const PageRef& p: stillThere({page})) {
        PageBackground background = p->getBackground();
        background.color = color;
        edit.setBackground(p, std::move(background));
    }
    finishCommand(edit, _("Page color changed"));
}

void PageController::setPageSize(const std::vector<PageRef>& pages, xoj::PageSize size) {
    startCommand(Selection::STAYS);
    EditRecorder edit(doc);
    {
        EditRecorder::Together together(edit);
        for (const PageRef& page: stillThere(pages)) {
            edit.setPageSize(page, size);
        }
    }
    finishCommand(edit, _("Page size changed"));
}

auto PageController::pagesAt(const std::vector<size_t>& numbers) const -> std::vector<PageRef> {
    auto lock = std::shared_lock(doc);
    std::vector<PageRef> pages;
    pages.reserve(numbers.size());
    for (const size_t number: numbers) {
        if (PageRef page = doc.getPage(number)) {
            pages.push_back(std::move(page));
        }
    }
    return pages;
}

auto PageController::stillThere(const std::vector<PageRef>& pages) const -> std::vector<PageRef> {
    std::unordered_set<PageRef> there;
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        there.insert(doc.getPage(i));
    }
    std::vector<PageRef> found;
    std::copy_if(pages.begin(), pages.end(), std::back_inserter(found),
                 [&](const PageRef& page) { return there.contains(page); });
    return found;
}

auto PageController::currentPage() const -> PageRef {
    auto lock = std::shared_lock(doc);
    return doc.getPage(view.currentPage());
}
