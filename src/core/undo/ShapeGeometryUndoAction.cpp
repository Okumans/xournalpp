#include "ShapeGeometryUndoAction.h"

#include <utility>  // for move

#include "model/Shape.h"    // for Shape
#include "model/XojPage.h"  // for XojPage
#include "util/Range.h"     // for Range

ShapeGeometryUndoAction::ShapeGeometryUndoAction(const PageRef& page, std::string text):
        UndoAction("ShapeGeometryUndoAction"), text(std::move(text)) {
    this->page = page;
}

void ShapeGeometryUndoAction::add(Shape* s, ShapeGeometry before, ShapeGeometry after) {
    data.push_back({s, std::move(before), std::move(after)});
}

auto ShapeGeometryUndoAction::empty() const -> bool { return data.empty(); }

auto ShapeGeometryUndoAction::apply(bool useAfter) -> bool {
    Range range;
    for (Entry& e: data) {
        // The old and the new extent: an end moving away leaves its old place to repaint
        range = range.unite(Range(e.shape->getBoundingBox()));
        e.shape->setGeometry(useAfter ? e.after : e.before);
        range = range.unite(Range(e.shape->getBoundingBox()));
    }
    this->changed = range;
    return true;
}

auto ShapeGeometryUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto ShapeGeometryUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void ShapeGeometryUndoAction::tell(Control*) {
    if (!this->data.empty()) {
        this->page->fireRangeChanged(this->changed);
    }
}

auto ShapeGeometryUndoAction::getText() -> std::string { return text; }
