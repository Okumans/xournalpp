#include "ShapeGeometryUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"
#include "model/Document.h"
#include "model/Shape.h"    // for Shape
#include "model/XojPage.h"  // for XojPage
#include "util/Range.h"     // for Range

ShapeGeometryUndoAction::ShapeGeometryUndoAction(const PageRef& page, Layer* layer, std::string text):
        UndoAction("ShapeGeometryUndoAction"), layer(layer), text(std::move(text)) {
    this->page = page;
}

void ShapeGeometryUndoAction::add(Shape* s, ShapeGeometry before, ShapeGeometry after) {
    data.push_back({s, std::move(before), std::move(after)});
}

auto ShapeGeometryUndoAction::empty() const -> bool { return data.empty(); }

auto ShapeGeometryUndoAction::apply(Control* control, bool useAfter) -> bool {
    if (data.empty()) {
        return true;
    }

    Range range;
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        for (Entry& e: data) {
            // The old and the new extent: an end moving away leaves its old place to repaint
            range = range.unite(Range(e.shape->getBoundingBox()));
            e.shape->setGeometry(useAfter ? e.after : e.before);
            range = range.unite(Range(e.shape->getBoundingBox()));
        }
    }

    this->page->fireRangeChanged(range);
    this->undone = !useAfter;
    return true;
}

auto ShapeGeometryUndoAction::undo(Control* control) -> bool { return apply(control, false); }

auto ShapeGeometryUndoAction::redo(Control* control) -> bool { return apply(control, true); }

auto ShapeGeometryUndoAction::getText() -> std::string { return text; }
