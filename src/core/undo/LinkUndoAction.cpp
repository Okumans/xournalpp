#include "LinkUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
#include "model/Element.h"    // for Element
#include "model/XojPage.h"    // for XojPage
#include "util/Range.h"       // for Range
#include "util/i18n.h"        // for _

LinkUndoAction::LinkUndoAction(const PageRef& page): UndoAction("LinkUndoAction") { this->page = page; }

void LinkUndoAction::add(Element* element, LinkTargetPtr before, LinkTargetPtr after) {
    entries.push_back(Entry{element, std::move(before), std::move(after)});
}

bool LinkUndoAction::apply(Control* control, bool useAfter) {
    Range range;
    {
        std::unique_lock<Document> lock(*control->getDocument());
        for (const auto& e: entries) {
            e.element->setLink(useAfter ? e.after : e.before);
            range = range.unite(Range(e.element->getBoundingBox()));
        }
    }
    this->page->fireRangeChanged(range);
    this->undone = !useAfter;
    return true;
}

bool LinkUndoAction::undo(Control* control) { return apply(control, false); }

bool LinkUndoAction::redo(Control* control) { return apply(control, true); }

std::string LinkUndoAction::getText() { return _("Change link"); }
