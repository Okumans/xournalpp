/*
 * Xournal++
 *
 * The look of a shape as one value, and what a change of the style bar makes of it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>
#include <vector>

#include "control/stylebar/SelectionStyleProvider.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/stylebar/StyleEditProperties.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"
#include "undo/PropertyUndoAction.h"

namespace xoj::test {

struct ShapeLook {
    Color color;
    ShapeStyle style;

    bool operator==(const ShapeLook&) const = default;
};

inline std::unique_ptr<Shape> makeShape(ShapeKind kind, const ShapeLook& look) {
    return isClosedKind(kind) ? Shape::makeClosed(kind, {{10, 10}, 40, 20, 0}, look.color, look.style) :
                                Shape::makeLinear(kind, {{0, 0}, {30, 10}}, look.color, look.style);
}

inline void applyEditTo(Element& e, const xoj::stylebar::StyleEdit& edit) {
    PropertyUndoAction undo(nullptr);
    xoj::stylebar::StyleEditProperties(edit, {}).apply(e, undo);
}

inline ShapeLook applyEdit(ShapeKind kind, const ShapeLook& look, const xoj::stylebar::StyleEdit& edit) {
    const auto shape = makeShape(kind, look);
    applyEditTo(*shape, edit);
    return {shape->getColor(), shape->getStyle()};
}

/// The same for a label
inline void applyLabelEdit(ShapeKind kind, Text& label, const xoj::stylebar::StyleEdit& edit) {
    const auto shape = makeShape(kind, {});
    shape->setLabel(label.cloneText());
    applyEditTo(*shape, edit);
    label.setFont(shape->getLabel()->getFont());
    label.setColor(shape->getLabel()->getColor());
    label.setAlignment(shape->getLabel()->getAlign());
    label.setStyleRuns(shape->getLabel()->getStyleRuns());
}

/// What the bar shows for these shapes
inline xoj::stylebar::StyleBarState summarize(const std::vector<const Shape*>& shapes) {
    return xoj::stylebar::makeSelectionState({shapes.begin(), shapes.end()}, {});
}

}  // namespace xoj::test
