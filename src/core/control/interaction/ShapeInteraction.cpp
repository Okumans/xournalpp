#include "ShapeInteraction.h"

#include "control/ToolEnums.h"   // for TOOL_SMART_SELECT
#include "gui/PageView.h"        // for XojPageView
#include "gui/XournalView.h"     // for XournalView
#include "model/Shape.h"         // for Shape
#include "model/ShapeHitTest.h"  // for hitTest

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
    // The line is cut around its label: the label's text is an Outline hit of its own (see xoj::shape::hitTest)
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

bool LinearShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

}  // namespace xoj::interaction
