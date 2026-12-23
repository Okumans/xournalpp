#include "InsertDeletePageUndoAction.h"

#include <algorithm>     // for min
#include <mutex>         // for unique_lock
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"        // for Control
#include "control/ScrollHandler.h"  // for ScrollHandler
#include "gui/XournalppCursor.h"    // for XournalppCursor
#include "model/Document.h"         // for Document
#include "model/PageRef.h"          // for PageRef
#include "undo/UndoAction.h"        // for UndoAction
#include "util/Util.h"              // for npos
#include "util/i18n.h"              // for _

InsertDeletePageUndoAction::InsertDeletePageUndoAction(const PageRef& page, size_t pagePos, bool inserted):
        UndoAction("InsertDeletePageUndoAction") {
    this->inserted = inserted;
    this->page = page;
    this->pagePos = pagePos;
}

InsertDeletePageUndoAction::~InsertDeletePageUndoAction() { this->page = nullptr; }

auto InsertDeletePageUndoAction::undo(Control* control) -> bool {
    if (this->inserted) {
        return deletePage(control);
    }


    return insertPage(control);
}

auto InsertDeletePageUndoAction::redo(Control* control) -> bool {
    if (this->inserted) {
        return insertPage(control);
    }


    return deletePage(control);
}

auto InsertDeletePageUndoAction::insertPage(Control* control) -> bool {
    Document* doc = control->getDocument();

    // just in case there would be a hang here,
    // we'll clear the selection in redo as well
    control->clearSelectionEndText();

    size_t insertPos = this->pagePos;
    {
        std::unique_lock<Document> lock(*doc);
        insertPos = std::min(this->pagePos, doc->getPageCount());
        doc->insertPage(this->page, insertPos);
    }

    control->firePageInserted(insertPos);
    control->getCursor()->updateCursor();
    control->getScrollHandler()->scrollToPage(insertPos);
    control->firePageSelected(insertPos);

    return true;
}

auto InsertDeletePageUndoAction::deletePage(Control* control) -> bool {
    Document* doc = control->getDocument();

    // in order to fix the hang, we need to get out
    // of text mode
    //***This might kill whatever we've got selected
    control->clearSelectionEndText();

    size_t pNr = npos;
    {
        std::shared_lock<Document> lock(*doc);
        pNr = doc->indexOf(page);
    }
    if (pNr == npos) {
        // this should not happen
        return false;
    }

    // first send event, then delete page...
    control->firePageDeleted(pNr);
    size_t pageCount = 0;
    {
        std::unique_lock<Document> lock(*doc);
        doc->deletePage(pNr);
        pageCount = doc->getPageCount();
    }
    control->firePageSelected(std::min(control->getCurrentPageNo(), pageCount - 1));
    return true;
}

auto InsertDeletePageUndoAction::getText() -> std::string {
    if (this->inserted) {
        return _("Page inserted");
    }


    return _("Page deleted");
}
