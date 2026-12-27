#include "ShapeLabelUndoAction.h"

#include <memory>   // for unique_ptr
#include <utility>  // for move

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

auto ShapeLabelUndoAction::apply(const Text* label, const ShapeGeometry& geometry) -> bool {
    this->changed = Range(shape->getBoundingBox());
    put(*shape, label, geometry);
    this->changed = this->changed.unite(Range(shape->getBoundingBox()));
    return true;
}

auto ShapeLabelUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(before.get(), beforeGeometry); }

auto ShapeLabelUndoAction::repeat(const DocumentWrite&) -> bool { return apply(after.get(), afterGeometry); }

void ShapeLabelUndoAction::tell(Control*) { this->page->fireRangeChanged(this->changed); }

auto ShapeLabelUndoAction::getText() -> std::string { return _("Edit shape label"); }
