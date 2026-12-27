/*
 * Xournal++
 *
 * The commands on whole pages: insert, duplicate, delete, move, turn and resize, PDF pages
 *
 * @license GNU GPLv2 or later
 */

#include "PageController.h"

#include <algorithm>     // for sort, unique, remove_if
#include <memory>        // for make_unique, make_shared
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include "model/Document.h"                      // for Document
#include "model/DocumentChangeType.h"            // for DOCUMENT_CHANGE_PDF_UPDATED
#include "model/DocumentHandler.h"               // for DocumentHandler
#include "model/Layer.h"                         // for Layer
#include "model/PageTransform.h"                 // for PageChange
#include "model/PageType.h"                      // for PageType
#include "model/ShapeIds.h"                      // for remapIds
#include "model/XojPage.h"                       // for XojPage
#include "pdf/base/PdfDocumentEditor.h"          // for PdfDocumentEditor
#include "pdf/base/XojPdfPage.h"                 // for XojPdfPageSPtr
#include "undo/GroupUndoAction.h"                // for GroupUndoAction
#include "undo/InsertDeletePageUndoAction.h"     // for InsertDeletePageUndoAction
#include "undo/MovePagesUndoAction.h"            // for MovePagesUndoAction
#include "undo/PageBackgroundColorUndoAction.h"  // for PageBackgroundColorUndoAction
#include "undo/PdfEditUndoAction.h"              // for PdfEditUndoAction
#include "undo/TransformPagesUndoAction.h"       // for TransformPagesUndoAction
#include "undo/UndoRedoHandler.h"                // for UndoRedoHandler
#include "util/PlaceholderString.h"              // for PlaceholderString
#include "util/Util.h"                           // for npos
#include "util/i18n.h"                           // for _, FS, _F

#include "PageNavigation.h"  // for PageNavigation

using std::string;

PageController::PageController(Document& doc, UndoRedoHandler& undoRedo, DocumentHandler& events, PageNavigation& view):
        doc(doc), undoRedo(undoRedo), events(events), view(view) {}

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
    view.endEditing();

    const size_t totalPages = doc.getPageCount();
    // don't allow delete pages if we have less than 2 pages,
    // so we can be (more or less) sure there is at least one page.
    if (totalPages < 2) {
        return;
    }

    if (selected.empty() || selected.size() >= totalPages) {
        return;
    }

    removePages(selected);
    showPageAfterDelete(selected.front());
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

    view.endEditing();
    const PageRef current = currentPage();
    removePages(pages);

    doc.lock_shared();
    const size_t kept = doc.indexOf(current);
    doc.unlock_shared();
    showPageAfterDelete(kept != npos ? kept : pages.front());
    return true;
}

void PageController::removePages(const std::vector<size_t>& pages) {
    std::unique_ptr<GroupUndoAction> group = pages.size() > 1 ? std::make_unique<GroupUndoAction>() : nullptr;

    // Delete from highest to lowest index so earlier indices stay valid and undo restores lowest-to-highest.
    for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
        const size_t pNr = *it;
        doc.lock_shared();
        PageRef page = doc.getPage(pNr);
        doc.unlock_shared();
        if (!page) {
            continue;
        }

        // first send event, then delete page...
        events.firePageDeleted(pNr);

        doc.lock();
        doc.deletePage(pNr);
        doc.unlock();

        auto undo = std::make_unique<InsertDeletePageUndoAction>(page, pNr, false);
        if (group) {
            group->addAction(std::move(undo));
        } else {
            undoRedo.addUndoAction(std::move(undo));
        }
    }

    if (group) {
        undoRedo.addUndoAction(std::move(group));
    }
}

void PageController::showPageAfterDelete(size_t page) {
    page = std::min(page, doc.getPageCount() - 1);

    view.scrollToPage(page);
    view.selectPage(std::min(view.currentPage(), doc.getPageCount() - 1));
    view.updatePageNumbers();
    updatePageActions();
}

void PageController::duplicatePages(const std::vector<size_t>& selected) {
    // What is selected or being typed belongs to the page: back onto it before it is copied
    view.endEditing();

    if (selected.empty()) {
        return;
    }
    if (selected.size() == 1) {
        auto page = doc.getPage(selected.front());
        if (!page) {
            return;
        }
        auto pageCopy = std::make_shared<XojPage>(*page);
        for (Layer* l: pageCopy->getLayers()) {
            xoj::shape::remapIds(l->getElements());
        }
        insertPage(pageCopy, selected.front() + 1);
        return;
    }

    const size_t insertPos = selected.back() + 1;
    auto group = std::make_unique<GroupUndoAction>();
    std::vector<PageRef> copies;
    copies.reserve(selected.size());
    doc.lock_shared();
    for (size_t idx: selected) {
        if (auto page = doc.getPage(idx)) {
            auto pageCopy = std::make_shared<XojPage>(*page);
            for (Layer* l: pageCopy->getLayers()) {
                xoj::shape::remapIds(l->getElements());
            }
            copies.push_back(std::move(pageCopy));
        }
    }
    doc.unlock_shared();

    if (copies.empty()) {
        return;
    }

    doc.lock();
    for (size_t i = 0; i < copies.size(); ++i) {
        doc.insertPage(copies[i], insertPos + i);
        group->addAction(std::make_unique<InsertDeletePageUndoAction>(copies[i], insertPos + i, true));
    }
    doc.unlock();

    undoRedo.addUndoAction(std::move(group));
    for (size_t i = 0; i < copies.size(); ++i) {
        events.firePageInserted(insertPos + i);
    }
    view.updateCursor();
    view.scrollToPage(insertPos);
    view.selectPage(insertPos);
    updatePageActions();
}

void PageController::movePages(std::vector<size_t> sortedOldIndices, size_t insertBeforeIndex) {
    const size_t totalPages = doc.getPageCount();
    sortedOldIndices.erase(std::remove_if(sortedOldIndices.begin(), sortedOldIndices.end(),
                                          [totalPages](size_t idx) { return idx >= totalPages; }),
                           sortedOldIndices.end());
    std::sort(sortedOldIndices.begin(), sortedOldIndices.end());
    sortedOldIndices.erase(std::unique(sortedOldIndices.begin(), sortedOldIndices.end()), sortedOldIndices.end());

    auto moves = MovePagesUndoAction::computeMoves(sortedOldIndices, insertBeforeIndex, totalPages);
    if (moves.empty()) {
        return;
    }

    view.endEditing();
    const PageRef activePage = currentPage();

    {
        auto lock = std::unique_lock(doc);
        for (const auto& [from, to]: moves) {
            doc.movePage(from, to);
        }
    }

    for (const auto& [from, to]: moves) {
        events.firePageMoved(from, to);
    }

    undoRedo.addUndoAction(std::make_unique<MovePagesUndoAction>(std::move(moves), sortedOldIndices.size()));

    if (activePage) {
        const size_t newActiveIdx = doc.indexOf(activePage);
        if (newActiveIdx != npos) {
            view.selectPage(newActiveIdx);
            view.scrollToPage(newActiveIdx);
        }
    }
    updatePageActions();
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
    std::vector<PageRef> pages;
    {
        auto lock = std::unique_lock(doc);
        doc.ensurePdfBytesLoaded();
        for (size_t nr: pageNumbers) {
            if (auto page = doc.getPage(nr)) {
                pages.push_back(std::move(page));
            }
        }
    }

    auto action = std::make_unique<TransformPagesUndoAction>(pages, change);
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
    auto group = std::make_unique<GroupUndoAction>();
    {
        auto lock = std::unique_lock(doc);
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
        auto record = PdfEditRecord::perform(doc, edited.bytes, error);
        if (!record) {
            return error;
        }
        group->addAction(std::make_unique<PdfEditUndoAction>(std::move(*record), _("Page inserted")));

        position = std::min(position, doc.getPageCount());
        for (size_t i = 0; i < edited.pages.size(); ++i) {
            const auto pdfPage = doc.getPdfPage(edited.pages[i]);
            auto page = std::make_shared<XojPage>(pdfPage->getWidth(), pdfPage->getHeight());
            page->setBackgroundPdfPageNr(edited.pages[i]);
            doc.insertPage(page, position + i);
            group->addAction(std::make_unique<InsertDeletePageUndoAction>(page, position + i, true));
        }
    }

    undoRedo.addUndoAction(std::move(group));
    // The caches need the new PDF before the new pages come up
    events.fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    for (size_t i = 0; i < pdfPages.size(); ++i) {
        events.firePageInserted(position + i);
    }
    view.updateCursor();
    view.scrollToPage(position);
    view.selectPage(position);
    updatePageActions();
    return {};
}

void PageController::appendNewPdfPages() {
    size_t pageCount = 0;
    std::vector<std::pair<size_t, XojPdfPageSPtr>> newPdfPages;
    {
        auto lock = std::shared_lock(doc);
        pageCount = doc.getPageCount();
        const size_t pdfPageCount = doc.getPdfPageCount();

        // Pages may have been moved or inserted in any order: the new ones come after the highest one shown anywhere
        size_t next = 0;
        for (size_t i = 0; i < pageCount; ++i) {
            const auto page = doc.getPage(i);
            if (page->getBackgroundType().isPdfPage() && page->getPdfPageNr() < pdfPageCount) {
                next = std::max(next, page->getPdfPageNr() + 1);
            }
        }
        for (; next < pdfPageCount; ++next) {
            newPdfPages.emplace_back(next, doc.getPdfPage(next));
        }
    }

    if (newPdfPages.empty()) {
        string msg = FS(_F("No pdf pages available to append. You may need to reopen the document first."));
        view.showError(msg);
        return;
    }
    for (const auto& [pdfPageNr, pdf]: newPdfPages) {
        if (pdf) {
            auto newPage = std::make_shared<XojPage>(pdf->getWidth(), pdf->getHeight());
            newPage->setBackgroundPdfPageNr(pdfPageNr);
            insertPage(newPage, pageCount++);
        } else {
            string msg = FS(_F("Unable to retrieve pdf page."));  // should not happen
            view.showError(msg);
        }
    }
}

void PageController::insertPage(const PageRef& page, size_t position, bool shouldScrollToPage) {
    doc.lock();
    doc.insertPage(page, position);  // insert the new page to the document and update page numbers
    doc.unlock();
    undoRedo.addUndoAction(std::make_unique<InsertDeletePageUndoAction>(page, position, true));

    // notify document listeners about the inserted page; this creates the new XojViewPage, recalculates the layout
    // and creates a preview page in the sidebar
    events.firePageInserted(position);

    view.updateCursor();

    // make the inserted page fully visible (or at least as much from the top which fits on the screen),
    // and make the page appear selected
    if (shouldScrollToPage) {
        view.scrollToPage(position);
        view.selectPage(position);
    }

    updatePageActions();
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
    doc.lock_shared();
    XojPdfPageSPtr pdf = doc.getPdfPage(pdfPage);
    doc.unlock_shared();

    if (pdf) {
        auto page = std::make_shared<XojPage>(pdf->getWidth(), pdf->getHeight());
        page->setBackgroundPdfPageNr(pdfPage);
        insertPage(page, position);
    }
}

void PageController::setBackgroundColor(const PageRef& page, Color color) {
    const Color before = page->getBackgroundColor();
    if (color != before) {
        UndoActionPtr step = std::make_unique<PageBackgroundColorUndoAction>(page, before, color);
        undoRedo.performAndAdd(step);
    }
}

auto PageController::currentPage() const -> PageRef {
    doc.lock_shared();
    PageRef p = doc.getPage(view.currentPage());
    doc.unlock_shared();

    return p;
}
