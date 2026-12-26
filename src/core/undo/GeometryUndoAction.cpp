#include "GeometryUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
#include "model/Element.h"    // for Element
#include "model/XojPage.h"    // for XojPage
#include "util/Range.h"       // for Range

GeometryUndoAction::GeometryUndoAction(const PageRef& page, std::string text):
        UndoAction("GeometryUndoAction"), text(std::move(text)) {
    this->page = page;
}

void GeometryUndoAction::add(Element* e, ElementGeometryPtr before, ElementGeometryPtr after) {
    this->entries.push_back({e, std::move(before), std::move(after)});
}

void GeometryUndoAction::restore(Control* control, ElementGeometryPtr Entry::* geometry) {
    Range changed;
    {
        std::unique_lock<Document> lock(*control->getDocument());
        for (const Entry& entry: this->entries) {
            changed = changed.unite(Range(entry.element->getBoundingBox()));
            (entry.*geometry)->restore(*entry.element);
            changed = changed.unite(Range(entry.element->getBoundingBox()));
        }
    }
    if (changed.isValid()) {
        this->page->fireRangeChanged(changed);
    }
}

auto GeometryUndoAction::undo(Control* control) -> bool {
    restore(control, &Entry::before);
    this->undone = true;
    return true;
}

auto GeometryUndoAction::redo(Control* control) -> bool {
    restore(control, &Entry::after);
    this->undone = false;
    return true;
}

auto GeometryUndoAction::getText() -> std::string { return this->text; }
