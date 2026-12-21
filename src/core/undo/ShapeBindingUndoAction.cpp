#include "ShapeBindingUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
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

auto ShapeBindingUndoAction::apply(Control* control, bool useAfter) -> bool {
    if (this->data.empty()) {
        return true;
    }

    Range range;
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        for (Entry& e: this->data) {
            const auto& target = useAfter ? e.after : e.before;
            // Clear both ends before setting to avoid triggering setBinding()'s same-target assert when swapping.
            e.shape->setBinding(ShapeEnd::Start, {});
            e.shape->setBinding(ShapeEnd::End, {});
            e.shape->setBinding(ShapeEnd::Start, target[0]);
            e.shape->setBinding(ShapeEnd::End, target[1]);
            range = range.unite(Range(e.shape->getBoundingBox()));
        }
    }

    if (this->page && range.isValid()) {
        this->page->fireRangeChanged(range);
    }
    this->undone = !useAfter;
    return true;
}

auto ShapeBindingUndoAction::undo(Control* control) -> bool { return apply(control, false); }

auto ShapeBindingUndoAction::redo(Control* control) -> bool { return apply(control, true); }

auto ShapeBindingUndoAction::getText() -> std::string { return this->text; }
