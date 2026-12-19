#include "ShapeInteraction.h"

#include "control/ToolEnums.h"   // for TOOL_SMART_SELECT
#include "gui/PageView.h"        // for XojPageView
#include "gui/XournalView.h"     // for XournalView
#include "model/Shape.h"         // for Shape
#include "model/ShapeHitTest.h"  // for hitTest
#include "model/Text.h"          // for Text
#include "util/Point.h"          // for Point
#include "util/Rectangle.h"      // for Rectangle

namespace xoj::interaction {

namespace {
/// Ends the selection (which may free the shape) and opens the label editor on the shape, found again on the page
/// by its address and id.
bool editLabel(const Shape& shape, const ActivateContext& ctx) {
    XojPageView& view = ctx.view;
    const Element* identity = &shape;
    const ShapeId id = shape.getId();
    if (ctx.tool == TOOL_SMART_SELECT) {
        // The second press started a Smart Select gesture (maybe moving the selection): end it first
        view.cancelSmartSelect();
    }
    view.getXournal()->clearSelection();
    // `shape` may be gone from here on
    return view.startShapeLabel(identity, id, ctx.x, ctx.y);
}
}  // namespace

Hit ClosedShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

bool ClosedShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

Hit LinearShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    const auto& shape = static_cast<const Shape&>(e);
    const Hit hit = xoj::shape::hitTest(shape, x, y, ctx.zoom, ctx.purpose);
    if (hit.kind == HitKind::None && ctx.purpose == HitPurpose::Activate) {
        // The line is cut around its label: a double-click on the label's text edits it
        if (const Text* label = shape.getLabel();
            label && label->getBoundingBox().contains(xoj::util::Point<double>(x, y))) {
            return {HitKind::Interior, 0.0, false};
        }
    }
    return hit;
}

bool LinearShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

}  // namespace xoj::interaction
