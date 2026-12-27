#include "LinkUndoAction.h"

#include <utility>  // for move

#include "model/Element.h"    // for Element
#include "model/XojPage.h"    // for XojPage
#include "util/Range.h"       // for Range
#include "util/i18n.h"        // for _

LinkUndoAction::LinkUndoAction(const PageRef& page): UndoAction("LinkUndoAction") { this->page = page; }

void LinkUndoAction::add(Element* element, LinkTargetPtr before, LinkTargetPtr after) {
    entries.push_back(Entry{element, std::move(before), std::move(after)});
}

bool LinkUndoAction::apply(bool useAfter) {
    Range range;
    for (const auto& e: entries) {
        e.element->setLink(useAfter ? e.after : e.before);
        range = range.unite(Range(e.element->getBoundingBox()));
    }
    this->changed = range;
    return true;
}

auto LinkUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto LinkUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void LinkUndoAction::tell(Control*) { this->page->fireRangeChanged(this->changed); }

std::string LinkUndoAction::getText() { return _("Change link"); }
