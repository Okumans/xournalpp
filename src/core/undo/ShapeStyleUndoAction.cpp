#include "ShapeStyleUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"
#include "model/Document.h"
#include "model/Shape.h"    // for Shape
#include "model/Text.h"     // for Text
#include "model/XojPage.h"  // for XojPage
#include "util/Range.h"     // for Range
#include "util/i18n.h"      // for _

#include "ShapeLabelUndoAction.h"  // for ShapeLabelUndoAction::put

ShapeStyleUndoAction::ShapeStyleUndoAction(const PageRef& page, Layer* layer):
        UndoAction("ShapeStyleUndoAction"), layer(layer) {
    this->page = page;
}

void ShapeStyleUndoAction::add(Shape* shape, xoj::shapestyle::ShapeLook before, xoj::shapestyle::ShapeLook after) {
    data.push_back({shape, std::move(before), std::move(after), std::nullopt});
}

void ShapeStyleUndoAction::add(Shape* shape, xoj::shapestyle::ShapeLook before, xoj::shapestyle::ShapeLook after,
                               LabelChange label) {
    data.push_back({shape, std::move(before), std::move(after), std::move(label)});
}

auto ShapeStyleUndoAction::empty() const -> bool { return data.empty(); }

auto ShapeStyleUndoAction::apply(Control* control, bool useAfter) -> bool {
    if (data.empty()) {
        return true;
    }

    Range range;
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        for (Entry& e: data) {
            // Width and arrow heads change the bounding box: repaint the old and the new one
            range = range.unite(Range(e.shape->getBoundingBox()));
            const xoj::shapestyle::ShapeLook& look = useAfter ? e.after : e.before;
            e.shape->setColor(look.color);
            e.shape->setStyle(look.style);
            if (e.label) {
                // The label and its geometry travel with the look: one step
                const Text* label = useAfter ? e.label->after.get() : e.label->before.get();
                ShapeLabelUndoAction::put(*e.shape, label, useAfter ? e.label->afterGeometry : e.label->beforeGeometry);
            }
            range = range.unite(Range(e.shape->getBoundingBox()));
        }
    }

    this->page->fireRangeChanged(range);
    this->undone = !useAfter;
    return true;
}

auto ShapeStyleUndoAction::undo(Control* control) -> bool { return apply(control, false); }

auto ShapeStyleUndoAction::redo(Control* control) -> bool { return apply(control, true); }

auto ShapeStyleUndoAction::getText() -> std::string { return _("Change shape style"); }
