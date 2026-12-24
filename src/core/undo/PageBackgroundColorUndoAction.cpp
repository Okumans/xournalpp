#include "PageBackgroundColorUndoAction.h"

#include <mutex>  // for unique_lock

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
#include "model/XojPage.h"    // for XojPage
#include "util/Util.h"        // for npos
#include "util/i18n.h"        // for _

PageBackgroundColorUndoAction::PageBackgroundColorUndoAction(const PageRef& page, Color oldColor, Color newColor):
        UndoAction("PageBackgroundColorUndoAction"), oldColor(oldColor), newColor(newColor) {
    this->page = page;
}

auto PageBackgroundColorUndoAction::apply(Control* control, const PageRef& page, Color color) -> bool {
    Document* doc = control->getDocument();
    size_t pageNr = npos;
    {
        std::unique_lock<Document> lock(*doc);
        pageNr = doc->indexOf(page);
        if (pageNr == npos) {
            return false;
        }
        page->setBackgroundColor(color);
    }
    control->firePageChanged(pageNr);
    return true;
}

auto PageBackgroundColorUndoAction::undo(Control* control) -> bool {
    this->undone = true;
    return apply(control, this->page, this->oldColor);
}

auto PageBackgroundColorUndoAction::redo(Control* control) -> bool {
    this->undone = false;
    return apply(control, this->page, this->newColor);
}

auto PageBackgroundColorUndoAction::getText() -> std::string { return _("Page color changed"); }
