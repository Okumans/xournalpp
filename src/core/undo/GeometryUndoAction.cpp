#include "GeometryUndoAction.h"

#include <utility>  // for move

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

void GeometryUndoAction::restore(ElementGeometryPtr Entry::* geometry) {
    this->changed = {};
    for (const Entry& entry: this->entries) {
        this->changed = this->changed.unite(Range(entry.element->getBoundingBox()));
        (entry.*geometry)->restore(*entry.element);
        this->changed = this->changed.unite(Range(entry.element->getBoundingBox()));
    }
}

auto GeometryUndoAction::takeBack(const DocumentWrite&) -> bool {
    restore(&Entry::before);
    return true;
}

auto GeometryUndoAction::repeat(const DocumentWrite&) -> bool {
    restore(&Entry::after);
    return true;
}

void GeometryUndoAction::tell(Control*) {
    if (this->changed.isValid()) {
        this->page->fireRangeChanged(this->changed);
    }
}

auto GeometryUndoAction::getText() -> std::string { return this->text; }
