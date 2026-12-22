#include "ShapeLabelUndoAction.h"

#include <memory>   // for unique_ptr
#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
#include "model/PageRef.h"    // for PageRef
#include "model/Shape.h"      // for Shape
#include "model/Text.h"       // for Text
#include "model/XojPage.h"    // for XojPage
#include "util/Range.h"       // for Range
#include "util/i18n.h"        // for _

#include "UndoAction.h"  // for UndoAction

ShapeLabelUndoAction::ShapeLabelUndoAction(const PageRef& page, Shape* shape, std::unique_ptr<Text> before,
                                           const ShapeGeometry& beforeGeometry, std::unique_ptr<Text> after,
                                           const ShapeGeometry& afterGeometry):
        UndoAction("ShapeLabelUndoAction"),
        shape(shape),
        before(std::move(before)),
        beforeGeometry(beforeGeometry),
        after(std::move(after)),
        afterGeometry(afterGeometry) {
    this->page = page;
}

ShapeLabelUndoAction::~ShapeLabelUndoAction() = default;

void ShapeLabelUndoAction::put(Shape& shape, const Text* label, const ShapeGeometry& geometry) {
    // setLabel may grow the box: setGeometry puts back exactly what was there
    shape.setLabel(label ? label->cloneText() : nullptr);
    if (shape.isClosed()) {
        shape.setGeometry(geometry);
    }
}

auto ShapeLabelUndoAction::apply(Control* control, const Text* label, const ShapeGeometry& geometry, bool undone)
        -> bool {
    Range range;
    {
        const std::unique_lock<Document> lock(*control->getDocument());
        range = Range(shape->getBoundingBox());
        put(*shape, label, geometry);
        range = range.unite(Range(shape->getBoundingBox()));
    }
    this->page->fireRangeChanged(range);
    this->undone = undone;
    return true;
}

auto ShapeLabelUndoAction::undo(Control* control) -> bool { return apply(control, before.get(), beforeGeometry, true); }

auto ShapeLabelUndoAction::redo(Control* control) -> bool { return apply(control, after.get(), afterGeometry, false); }

auto ShapeLabelUndoAction::getText() -> std::string { return _("Edit shape label"); }
