#include "ShapeBindingUndoAction.h"

#include <utility>  // for move

#include "model/Shape.h"      // for Shape
#include "model/XojPage.h"    // for XojPage
#include "util/Range.h"       // for Range

ShapeBindingUndoAction::ShapeBindingUndoAction(const PageRef& page, std::string text):
        UndoAction("ShapeBindingUndoAction"), text(std::move(text)) {
    this->page = page;
}

void ShapeBindingUndoAction::add(Shape* s, std::array<ShapeBinding, 2> before, std::array<ShapeBinding, 2> after) {
    this->data.push_back({s, before, after});
}

auto ShapeBindingUndoAction::empty() const -> bool { return this->data.empty(); }

auto ShapeBindingUndoAction::apply(bool useAfter) -> bool {
    Range range;
    for (Entry& e: this->data) {
        const auto& target = useAfter ? e.after : e.before;
        // Clear both ends before setting to avoid triggering setBinding()'s same-target assert when swapping.
        e.shape->setBinding(ShapeEnd::Start, {});
        e.shape->setBinding(ShapeEnd::End, {});
        e.shape->setBinding(ShapeEnd::Start, target[0]);
        e.shape->setBinding(ShapeEnd::End, target[1]);
        range = range.unite(Range(e.shape->getBoundingBox()));
    }

    this->changed = range;
    return true;
}

auto ShapeBindingUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto ShapeBindingUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void ShapeBindingUndoAction::tell(Control*) {
    if (this->page && this->changed.isValid()) {
        this->page->fireRangeChanged(this->changed);
    }
}

auto ShapeBindingUndoAction::getText() -> std::string { return this->text; }
