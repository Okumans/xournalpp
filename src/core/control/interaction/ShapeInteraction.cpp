#include "ShapeInteraction.h"

#include "model/Shape.h"         // for Shape
#include "model/ShapeHitTest.h"  // for hitTest

namespace xoj::interaction {

Hit ClosedShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

Hit LinearShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

}  // namespace xoj::interaction
