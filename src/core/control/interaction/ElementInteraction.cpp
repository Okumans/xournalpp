#include "ElementInteraction.h"

#include <algorithm>  // for none_of
#include <array>      // for array
#include <cstddef>    // for size_t

#include "model/Element.h"  // for Element, ElementType
#include "model/Shape.h"    // for Shape
#include "util/Assert.h"    // for xoj_assert

#include "ImageInteraction.h"     // for ImageInteraction
#include "LinkInteraction.h"      // for LinkInteraction
#include "ShapeInteraction.h"     // for ClosedShapeInteraction, LineInteraction, ArrowInteraction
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

SelectionLook ElementInteraction::selectionLook(const Element&) const { return SelectionLook::Frame; }

std::vector<ElementHandle> ElementInteraction::handles(const Element&) const { return {}; }

std::unique_ptr<HandleDrag> ElementInteraction::beginHandleDrag(Element&, const ElementHandle&,
                                                                const HandleDragContext&) const {
    return nullptr;
}

void HandleDrag::paintFeedback(cairo_t*, double) const {}

namespace {
// The shape interactions. Constant-initialised (no constructor runs), so the table below may point at them.
const ClosedShapeInteraction closedShape{};
const LineInteraction lineShape{};
const ArrowInteraction arrowShape{};

/// One entry per ShapeKind, in the order of the enum. A new kind adds an entry (and SHAPE_KIND_COUNT grows).
constexpr std::array<const ElementInteraction*, SHAPE_KIND_COUNT> SHAPE_TABLE{
        &closedShape,  // Rectangle
        &closedShape,  // Diamond
        &closedShape,  // Ellipse
        &lineShape,    // Line
        &arrowShape,   // Arrow
};
static_assert(std::none_of(SHAPE_TABLE.begin(), SHAPE_TABLE.end(), [](const auto* i) { return i == nullptr; }),
              "every ShapeKind needs an interaction");
static_assert(static_cast<std::size_t>(ShapeKind::Rectangle) == 0 && static_cast<std::size_t>(ShapeKind::Arrow) == 4,
              "SHAPE_TABLE follows the order of ShapeKind");
}  // namespace

const ElementInteraction& interactionFor(ShapeKind kind) {
    const auto k = static_cast<std::size_t>(kind);
    xoj_assert_message(k < SHAPE_TABLE.size(), "interactionFor: unknown shape kind");
    return k < SHAPE_TABLE.size() ? *SHAPE_TABLE[k] : closedShape;
}

const ElementInteraction& interactionFor(const Element& e) {
    static const StrokeInteraction stroke;
    static const ImageInteraction image;
    static const TexImageInteraction texImage;
    static const TextInteraction text;
    static const LinkInteraction link;
    static const ElementInteraction fallback;

    // The registry: one entry per element type, the one place that switches on it. A new element type adds an
    // implementation and a case here; a new shape kind adds an entry to SHAPE_TABLE.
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
            return interactionFor(static_cast<const Shape&>(e).getKind());
    }
    xoj_assert_message(false, "interactionFor: unknown element type");
    return fallback;
}

}  // namespace xoj::interaction
