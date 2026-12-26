/*
 * Xournal++
 *
 * The commands on whole pages: insert, duplicate, delete, move, turn and resize, PDF pages
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>     // for sort, unique, remove_if
#include <memory>        // for make_unique, make_shared
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <utility>       // for move
#include <vector>        // for vector

#include "control/Control.h"                 // for Control
#include "control/ScrollHandler.h"           // for ScrollHandler
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/XournalView.h"                 // for XournalView
#include "gui/XournalppCursor.h"             // for XournalppCursor
#include "gui/sidebar/Sidebar.h"             // for Sidebar
#include "model/Document.h"                  // for Document
#include "model/DocumentChangeType.h"        // for DOCUMENT_CHANGE_PDF_UPDATED
#include "model/Layer.h"                     // for Layer
#include "model/PageTransform.h"             // for PageChange
#include "model/PageType.h"                  // for PageType
#include "model/ShapeIds.h"                  // for remapIds
#include "model/XojPage.h"                   // for XojPage
#include "pdf/base/PdfDocumentEditor.h"      // for PdfDocumentEditor
#include "pdf/base/XojPdfPage.h"             // for XojPdfPageSPtr
#include "undo/GroupUndoAction.h"            // for GroupUndoAction
#include "undo/InsertDeletePageUndoAction.h"  // for InsertDeletePageUndoAction
#include "undo/MovePagesUndoAction.h"        // for MovePagesUndoAction
#include "undo/PdfEditUndoAction.h"          // for PdfEditUndoAction
#include "undo/TransformPagesUndoAction.h"   // for TransformPagesUndoAction
#include "util/PlaceholderString.h"          // for PlaceholderString
#include "util/Util.h"                       // for npos
#include "util/XojMsgBox.h"                  // for XojMsgBox
#include "util/i18n.h"                       // for _, FS, _F

using std::string;

std::vector<size_t> Control::getSelectedPageIndices() const {
    std::vector<size_t> selected;
    if (this->sidebar) {
        selected = this->sidebar->getSelectedPages();
    }
    const size_t pageCount = this->doc ? this->doc->getPageCount() : 0;
    selected.erase(std::remove_if(selected.begin(), selected.end(),
                                  [pageCount](size_t idx) { return idx == npos || idx >= pageCount; }),
                   selected.end());
    std::sort(selected.begin(), selected.end());
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    if (selected.empty()) {
        const size_t cur = getCurrentPageNo();
        if (cur != npos && cur < pageCount) {
            selected.push_back(cur);
        }
    }
    return selected;
}

void Control::updatePageActions() {
    if (!this->actionDB) {
        return;  // Without a window, there are no actions
    }
    auto currentPage = getCurrentPageNo();
    auto pageCount = this->doc->getPageCount();
    auto selected = getSelectedPageIndices();
    this->actionDB->enableAction(Action::DELETE_PAGE, pageCount > 1 && selected.size() < pageCount);
    this->actionDB->enableAction(Action::MOVE_PAGE_TOWARDS_BEGINNING, !selected.empty() && selected.front() > 0);
    this->actionDB->enableAction(Action::MOVE_PAGE_TOWARDS_END, !selected.empty() && selected.back() + 1 < pageCount);

    this->actionDB->enableAction(Action::GOTO_FIRST, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PREVIOUS, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PREVIOUS_ANNOTATED_PAGE, currentPage != 0);
    this->actionDB->enableAction(Action::GOTO_PAGE, pageCount > 1);
    this->actionDB->enableAction(Action::GOTO_NEXT, currentPage < pageCount - 1);
    this->actionDB->enableAction(Action::GOTO_LAST, currentPage < pageCount - 1);
    this->actionDB->enableAction(Action::GOTO_NEXT_ANNOTATED_PAGE, currentPage < pageCount - 1);
}

void Control::deletePage() {
    clearSelectionEndText();

    const size_t totalPages = this->doc->getPageCount();
    // don't allow delete pages if we have less than 2 pages,
    // so we can be (more or less) sure there is at least one page.
    if (totalPages < 2) {
        return;
    }

    auto selected = getSelectedPageIndices();
    if (selected.empty() || selected.size() >= totalPages) {
        return;
    }

    removePages(selected);
    showPageAfterDelete(selected.front());
}

bool Control::deletePages(std::vector<size_t> pages) {
    std::sort(pages.begin(), pages.end());
    pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
    if (pages.empty()) {
        return true;
    }
    const size_t totalPages = this->doc->getPageCount();
    if (pages.back() >= totalPages || pages.size() >= totalPages) {
        return false;
    }

    clearSelectionEndText();
    const PageRef current = getCurrentPage();
    removePages(pages);

    this->doc->lock_shared();
    const size_t kept = this->doc->indexOf(current);
    this->doc->unlock_shared();
    showPageAfterDelete(kept != npos ? kept : pages.front());
    return true;
}

void Control::removePages(const std::vector<size_t>& pages) {
    std::unique_ptr<GroupUndoAction> group = pages.size() > 1 ? std::make_unique<GroupUndoAction>() : nullptr;

    // Delete from highest to lowest index so earlier indices stay valid and undo restores lowest-to-highest.
    for (auto it = pages.rbegin(); it != pages.rend(); ++it) {
        const size_t pNr = *it;
        this->doc->lock_shared();
        PageRef page = doc->getPage(pNr);
        this->doc->unlock_shared();
        if (!page) {
            continue;
        }

        // first send event, then delete page...
        firePageDeleted(pNr);

        this->doc->lock();
        doc->deletePage(pNr);
        this->doc->unlock();

        auto undo = std::make_unique<InsertDeletePageUndoAction>(page, pNr, false);
        if (group) {
            group->addAction(std::move(undo));
        } else {
            this->undoRedo->addUndoAction(std::move(undo));
        }
    }

    if (group) {
        this->undoRedo->addUndoAction(std::move(group));
    }
}

void Control::showPageAfterDelete(size_t page) {
    page = std::min(page, this->doc->getPageCount() - 1);

    scrollHandler->scrollToPage(page);
    firePageSelected(std::min(getCurrentPageNo(), this->doc->getPageCount() - 1));
    if (this->win) {
        this->win->getXournal()->forceUpdatePagenumbers();
    }
    updatePageActions();
}

void Control::duplicatePage() {
    // What is selected or being typed belongs to the page: back onto it before it is copied
    clearSelectionEndText();

    auto selected = getSelectedPageIndices();
    if (selected.empty()) {
        return;
    }
    if (selected.size() == 1) {
        auto page = this->doc->getPage(selected.front());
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
    this->doc->lock_shared();
    for (size_t idx: selected) {
        if (auto page = this->doc->getPage(idx)) {
            auto pageCopy = std::make_shared<XojPage>(*page);
            for (Layer* l: pageCopy->getLayers()) {
                xoj::shape::remapIds(l->getElements());
            }
            copies.push_back(std::move(pageCopy));
        }
    }
    this->doc->unlock_shared();

    if (copies.empty()) {
        return;
    }

    this->doc->lock();
    for (size_t i = 0; i < copies.size(); ++i) {
        this->doc->insertPage(copies[i], insertPos + i);
        group->addAction(std::make_unique<InsertDeletePageUndoAction>(copies[i], insertPos + i, true));
    }
    this->doc->unlock();

    this->undoRedo->addUndoAction(std::move(group));
    for (size_t i = 0; i < copies.size(); ++i) {
        firePageInserted(insertPos + i);
    }
    getCursor()->updateCursor();
    scrollHandler->scrollToPage(insertPos);
    firePageSelected(insertPos);
    updatePageActions();
}

void Control::movePages(std::vector<size_t> sortedOldIndices, size_t insertBeforeIndex) {
    const size_t totalPages = this->doc->getPageCount();
    sortedOldIndices.erase(std::remove_if(sortedOldIndices.begin(), sortedOldIndices.end(),
                                          [totalPages](size_t idx) { return idx >= totalPages; }),
                           sortedOldIndices.end());
    std::sort(sortedOldIndices.begin(), sortedOldIndices.end());
    sortedOldIndices.erase(std::unique(sortedOldIndices.begin(), sortedOldIndices.end()), sortedOldIndices.end());

    auto moves = MovePagesUndoAction::computeMoves(sortedOldIndices, insertBeforeIndex, totalPages);
    if (moves.empty()) {
        return;
    }

    clearSelectionEndText();
    const PageRef activePage = getCurrentPage();

    {
        auto lock = std::unique_lock(*this->doc);
        for (const auto& [from, to]: moves) {
            this->doc->movePage(from, to);
        }
    }

    for (const auto& [from, to]: moves) {
        this->firePageMoved(from, to);
    }

    this->undoRedo->addUndoAction(std::make_unique<MovePagesUndoAction>(std::move(moves), sortedOldIndices.size()));

    if (activePage) {
        const size_t newActiveIdx = this->doc->indexOf(activePage);
        if (newActiveIdx != npos) {
            this->firePageSelected(newActiveIdx);
            this->getScrollHandler()->scrollToPage(newActiveIdx);
        }
    }
    updatePageActions();
}

void Control::movePageTowardsBeginning() {
    auto selected = getSelectedPageIndices();
    if (selected.empty() || selected.front() == 0) {
        return;
    }
    movePages(selected, selected.front() - 1);
}

void Control::movePageTowardsEnd() {
    auto selected = getSelectedPageIndices();
    const size_t pageCount = this->doc->getPageCount();
    if (selected.empty() || selected.back() + 1 >= pageCount) {
        return;
    }
    movePages(selected, selected.back() + 2);
}

void Control::rotatePages(const std::vector<size_t>& pageNumbers, int degreesCW) {
    xoj::PageChange change;
    change.degreesCW = degreesCW;
    transformPages(pageNumbers, change);
}

void Control::transformPages(const std::vector<size_t>& pageNumbers, const xoj::PageChange& change) {
    std::vector<PageRef> pages;
    {
        auto lock = std::unique_lock(*this->doc);
        this->doc->ensurePdfBytesLoaded();
        for (size_t nr: pageNumbers) {
            if (auto page = this->doc->getPage(nr)) {
                pages.push_back(std::move(page));
            }
        }
    }

    auto action = std::make_unique<TransformPagesUndoAction>(pages, change);
    if (action->empty()) {
        return;
    }
    if (!action->redo(this)) {
        XojMsgBox::showErrorToUser(this->getGtkWindow(), action->getErrorMessage());
        return;
    }
    this->undoRedo->addUndoAction(std::move(action));
}

auto Control::insertPdfPages(const fs::path& file, const std::vector<size_t>& pdfPages, size_t position)
        -> std::string {
    auto group = std::make_unique<GroupUndoAction>();
    {
        auto lock = std::unique_lock(*this->doc);
        const bool hasPdf = this->doc->ensurePdfBytesLoaded();
        if (!hasPdf) {
            // Pages that wait for a missing PDF would show the inserted one instead
            for (size_t i = 0; i < this->doc->getPageCount(); ++i) {
                if (this->doc->getPage(i)->getBackgroundType().isPdfPage()) {
                    return _("The background PDF of this document is missing. Locate it before inserting other PDF "
                             "pages.");
                }
            }
        }

        const auto edited = xoj::pdf::PdfDocumentEditor::appendPagesFromFile(this->doc->getPdfBytes(), file, pdfPages,
                                                                             this->doc->getPassword());
        if (!edited) {
            return edited.errorMessage;
        }
        std::string error;
        auto record = PdfEditRecord::perform(*this->doc, edited.bytes, error);
        if (!record) {
            return error;
        }
        group->addAction(std::make_unique<PdfEditUndoAction>(std::move(*record), _("Page inserted")));

        position = std::min(position, this->doc->getPageCount());
        for (size_t i = 0; i < edited.pages.size(); ++i) {
            const auto pdfPage = this->doc->getPdfPage(edited.pages[i]);
            auto page = std::make_shared<XojPage>(pdfPage->getWidth(), pdfPage->getHeight());
            page->setBackgroundPdfPageNr(edited.pages[i]);
            this->doc->insertPage(page, position + i);
            group->addAction(std::make_unique<InsertDeletePageUndoAction>(page, position + i, true));
        }
    }

    this->undoRedo->addUndoAction(std::move(group));
    // The caches need the new PDF before the new pages come up
    fireDocumentChanged(DOCUMENT_CHANGE_PDF_UPDATED);
    for (size_t i = 0; i < pdfPages.size(); ++i) {
        firePageInserted(position + i);
    }
    getCursor()->updateCursor();
    getScrollHandler()->scrollToPage(position);
    firePageSelected(position);
    updatePageActions();
    return {};
}

void Control::appendNewPdfPages() {
    size_t pageCount = 0;
    std::vector<std::pair<size_t, XojPdfPageSPtr>> newPdfPages;
    {
        auto lock = std::shared_lock(*this->doc);
        pageCount = this->doc->getPageCount();
        const size_t pdfPageCount = this->doc->getPdfPageCount();

        // Pages may have been moved or inserted in any order: the new ones come after the highest one shown anywhere
        size_t next = 0;
        for (size_t i = 0; i < pageCount; ++i) {
            const auto page = this->doc->getPage(i);
            if (page->getBackgroundType().isPdfPage() && page->getPdfPageNr() < pdfPageCount) {
                next = std::max(next, page->getPdfPageNr() + 1);
            }
        }
        for (; next < pdfPageCount; ++next) {
            newPdfPages.emplace_back(next, this->doc->getPdfPage(next));
        }
    }

    if (newPdfPages.empty()) {
        string msg = FS(_F("No pdf pages available to append. You may need to reopen the document first."));
        XojMsgBox::showErrorToUser(getGtkWindow(), msg);
        return;
    }
    for (const auto& [pdfPageNr, pdf]: newPdfPages) {
        if (pdf) {
            auto newPage = std::make_shared<XojPage>(pdf->getWidth(), pdf->getHeight());
            newPage->setBackgroundPdfPageNr(pdfPageNr);
            insertPage(newPage, pageCount++);
        } else {
            string msg = FS(_F("Unable to retrieve pdf page."));  // should not happen
            XojMsgBox::showErrorToUser(getGtkWindow(), msg);
        }
    }
}

void Control::insertPage(const PageRef& page, size_t position, bool shouldScrollToPage) {
    this->doc->lock();
    this->doc->insertPage(page, position);  // insert the new page to the document and update page numbers
    this->doc->unlock();
    undoRedo->addUndoAction(std::make_unique<InsertDeletePageUndoAction>(page, position, true));

    // notify document listeners about the inserted page; this creates the new XojViewPage, recalculates the layout
    // and creates a preview page in the sidebar
    firePageInserted(position);

    getCursor()->updateCursor();

    // make the inserted page fully visible (or at least as much from the top which fits on the screen),
    // and make the page appear selected
    if (shouldScrollToPage) {
        scrollHandler->scrollToPage(position);
        firePageSelected(position);
    }

    updatePageActions();
}

void Control::updateBackgroundSizeButton() {
    if (this->win == nullptr) {
        return;
    }

    // Update paper color button
    auto const& p = getCurrentPage();
    if (!p || this->win == nullptr) {
        return;
    }

    PageType bg = p->getBackgroundType();
    this->actionDB->enableAction(Action::PAPER_BACKGROUND_COLOR, !bg.isSpecial());
}
