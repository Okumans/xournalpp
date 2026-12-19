#include "ElementInteraction.h"

#include "model/Element.h"  // for Element, ElementType
#include "model/Shape.h"    // for Shape
#include "util/Assert.h"    // for xoj_assert

#include "ImageInteraction.h"     // for ImageInteraction
#include "LinkInteraction.h"      // for LinkInteraction
#include "ShapeInteraction.h"     // for ClosedShapeInteraction, LinearShapeInteraction
#include "StrokeInteraction.h"    // for StrokeInteraction
#include "TexImageInteraction.h"  // for TexImageInteraction
#include "TextInteraction.h"      // for TextInteraction

namespace xoj::interaction {

Hit ElementInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    const double r = ctx.purpose == HitPurpose::Activate ? CLASSIC_ACTIVATE_RADIUS : CLASSIC_PICK_RADIUS;
    // Rough check first, to avoid expensive calls to Stroke::distanceTo()
    if (!e.intersectsArea(x - r, y - r, 2. * r, 2. * r)) {
        return Hit::none();
    }
    const double d = e.distanceTo(x, y);
    return d < r ? Hit{HitKind::Outline, d} : Hit::none();
}

bool ElementInteraction::activate(const Element&, const ActivateContext&) const { return false; }

namespace {
const ElementInteraction& shapeInteractionFor(const Shape& s) {
    static const ClosedShapeInteraction closed;
    static const LinearShapeInteraction linear;
    return s.isClosed() ? static_cast<const ElementInteraction&>(closed) : linear;
}
}  // namespace

const ElementInteraction& interactionFor(const Element& e) {
    static const StrokeInteraction stroke;
    static const ImageInteraction image;
    static const TexImageInteraction texImage;
    static const TextInteraction text;
    static const LinkInteraction link;
    static const ElementInteraction fallback;

    // The registry: one entry per element type. A new kind adds an implementation and a case here.
    switch (e.getType()) {
        case ELEMENT_STROKE:
            return stroke;
        case ELEMENT_IMAGE:
            return image;
        case ELEMENT_TEXIMAGE:
            return texImage;
        case ELEMENT_TEXT:
            return text;
        case ELEMENT_LINK:
            return link;
        case ELEMENT_SHAPE:
            return shapeInteractionFor(static_cast<const Shape&>(e));
    }
    xoj_assert_message(false, "interactionFor: unknown element type");
    return fallback;
}

}  // namespace xoj::interaction
