#include "ShapeStyleUndoAction.h"

#include <utility>  // for move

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

void ShapeStyleUndoAction::add(Shape* shape, xoj::stylebar::ShapeLook before, xoj::stylebar::ShapeLook after) {
    data.push_back({shape, std::move(before), std::move(after), std::nullopt});
}

void ShapeStyleUndoAction::add(Shape* shape, xoj::stylebar::ShapeLook before, xoj::stylebar::ShapeLook after,
                               LabelChange label) {
    data.push_back({shape, std::move(before), std::move(after), std::move(label)});
}

auto ShapeStyleUndoAction::empty() const -> bool { return data.empty(); }

auto ShapeStyleUndoAction::apply(bool useAfter) -> bool {
    Range range;
    for (Entry& e: data) {
        // Width and arrow heads change the bounding box: repaint the old and the new one
        range = range.unite(Range(e.shape->getBoundingBox()));
        const xoj::stylebar::ShapeLook& look = useAfter ? e.after : e.before;
        e.shape->setColor(look.color);
        e.shape->setStyle(look.style);
        if (e.label) {
            // The label and its geometry travel with the look: one step
            const Text* label = useAfter ? e.label->after.get() : e.label->before.get();
            ShapeLabelUndoAction::put(*e.shape, label, useAfter ? e.label->afterGeometry : e.label->beforeGeometry);
        }
        range = range.unite(Range(e.shape->getBoundingBox()));
    }
    this->changed = range;
    return true;
}

auto ShapeStyleUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto ShapeStyleUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void ShapeStyleUndoAction::tell(Control*) {
    if (!this->data.empty()) {
        this->page->fireRangeChanged(this->changed);
    }
}

auto ShapeStyleUndoAction::getText() -> std::string { return _("Change shape style"); }
