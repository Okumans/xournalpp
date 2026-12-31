#include "ElementInteraction.h"

#include <array>    // for array
#include <cstddef>  // for size_t

#include "model/Element.h"        // for Element, ElementType
#include "model/Shape.h"          // for Shape
#include "model/ShapeBinding.h"   // for bindTargetGeometry
#include "model/ShapeGeometry.h"  // for containsPoint, distanceToOutline
#include "util/Assert.h"          // for xoj_assert
#include "util/Matrix.h"          // for Matrix
#include "view/LinkLook.h"        // for LinkLook, OutlineLook

#include "ImageInteraction.h"     // for ImageInteraction
#include "LinkInteraction.h"      // for LinkInteraction
#include "ShapeInteraction.h"     // for ClosedShapeInteraction, LineInteraction, ArrowInteraction
#include "StrokeInteraction.h"    // for StrokeInteraction
#include "TexImageInteraction.h"  // for TexImageInteraction
#include "TextInteraction.h"      // for TextInteraction

namespace xoj::interaction {

Hit ElementInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    if (ctx.purpose == HitPurpose::Bind) {
        // Nothing for a kind which has no outline to bind to
        return hitTestBindTarget(e, x, y, ctx, /*wholeInterior=*/true);
    }
    const double r = ctx.purpose == HitPurpose::Activate ? CLASSIC_ACTIVATE_RADIUS : CLASSIC_PICK_RADIUS;
    // Rough check first, to avoid expensive calls to Stroke::distanceTo()
    if (!e.intersectsArea(x - r, y - r, 2. * r, 2. * r)) {
        return Hit::none();
    }
    const double d = e.distanceTo(x, y);
    return d < r ? Hit{HitKind::Outline, d} : Hit::none();
}

bool ElementInteraction::activate(const Element&, const ActivateContext&) const { return false; }

EraserEffect ElementInteraction::eraserEffect(const Element&) const { return EraserEffect::None; }

bool ElementInteraction::eraserTouches(const Element& e, double x, double y, double halfSize) const {
    return e.distanceTo(x, y) <= halfSize;
}

std::vector<xoj::view::LinkedWords> ElementInteraction::linkedWords(const Element&) const { return {}; }

std::optional<Underline> ElementInteraction::underline(const Element&) const { return std::nullopt; }

std::unique_ptr<xoj::view::LinkLook> ElementInteraction::linkLook(const Element& e) const {
    using xoj::view::OutlineLook;
    return std::make_unique<OutlineLook>(std::vector{OutlineLook::border({}, e.getSelectionBounds())}, 0.0);
}

SelectionLook ElementInteraction::selectionLook(const Element&) const { return SelectionLook::Frame; }

std::vector<ElementHandle> ElementInteraction::handles(const Element&) const { return {}; }

std::unique_ptr<HandleDrag> ElementInteraction::beginHandleDrag(Element&, const ElementHandle&,
                                                                const HandleDragContext&) const {
    return nullptr;
}

HandleDragResult ElementInteraction::removeHandle(Element&, const ElementHandle&, const HandleDragContext&) const {
    return {nullptr, {}};
}

void HandleDrag::paintFeedback(cairo_t*, double) const {}

Range HandleDrag::feedbackBounds() const { return {}; }

std::optional<ElementHandle> HandleDrag::activeHandle() const { return std::nullopt; }

namespace {
// The shape interactions. Constant-initialised (no constructor runs), so the table below may point at them.
const ClosedShapeInteraction closedShape{};
const LineInteraction lineShape{};
const ArrowInteraction arrowShape{};

struct KindEntry {
    ShapeKind kind;
    const ElementInteraction* interaction;
};

/// One entry per ShapeKind, at the index of the kind. A kind added to the enum (SHAPE_KIND_COUNT grows) without an
/// entry here leaves a zero entry, which the static_assert below rejects.
constexpr std::array<KindEntry, SHAPE_KIND_COUNT> SHAPE_TABLE{{
        {ShapeKind::Rectangle, &closedShape},
        {ShapeKind::Diamond, &closedShape},
        {ShapeKind::Ellipse, &closedShape},
        {ShapeKind::Line, &lineShape},
        {ShapeKind::Arrow, &arrowShape},
}};

constexpr bool shapeTableIsComplete() {
    for (std::size_t i = 0; i < SHAPE_TABLE.size(); ++i) {
        if (SHAPE_TABLE[i].interaction == nullptr || SHAPE_TABLE[i].kind != static_cast<ShapeKind>(i)) {
            return false;
        }
    }
    return true;
}
static_assert(shapeTableIsComplete(),
              "SHAPE_TABLE needs one interaction per ShapeKind, at the index of the kind (the order of the enum)");
}  // namespace

Hit hitTestBindTarget(const Element& e, double x, double y, const HitContext& ctx, bool wholeInterior) {
    const auto geom = xoj::shape::bindTargetGeometry(e);
    if (!geom) {
        return Hit::none();
    }
    const xoj::util::Point<double> p(x, y);
    if (wholeInterior && xoj::shape::containsPoint(geom->outline, p)) {
        return {HitKind::Outline, 0.0, false};
    }
    const double bindTol = (ctx.bindSnapPx > 0.0 ? ctx.bindSnapPx : BIND_SNAP_PX) / (ctx.zoom > 0.0 ? ctx.zoom : 1.0);
    const double d = xoj::shape::distanceToOutline(geom->outline, p);
    return d < bindTol ? Hit{HitKind::Outline, d, false} : Hit::none();
}

const ElementInteraction& interactionFor(ShapeKind kind) {
    const auto k = static_cast<std::size_t>(kind);
    xoj_assert_message(k < SHAPE_TABLE.size(), "interactionFor: unknown shape kind");
    return k < SHAPE_TABLE.size() ? *SHAPE_TABLE[k].interaction : closedShape;
}

const ElementInteraction& interactionFor(const Element& e) {
    static const StrokeInteraction stroke;
    static const ImageInteraction image;
    static const TexImageInteraction texImage;
    static const TextInteraction text;
    static const LinkInteraction link;
    static const ElementInteraction fallback;

    // By the type of the element. A new shape kind adds an entry to SHAPE_TABLE instead
    static constexpr auto BY_TYPE = [] {
        std::array<const ElementInteraction*, ELEMENT_SHAPE + 1> table{};
        table[ELEMENT_STROKE] = &stroke;
        table[ELEMENT_IMAGE] = &image;
        table[ELEMENT_TEXIMAGE] = &texImage;
        table[ELEMENT_TEXT] = &text;
        table[ELEMENT_LINK] = &link;
        return table;
    }();

    if (e.getType() == ELEMENT_SHAPE) {
        return interactionFor(static_cast<const Shape&>(e).getKind());
    }
    // Any other kind behaves as every element with a frame does
    const auto type = static_cast<std::size_t>(e.getType());
    const ElementInteraction* own = type < BY_TYPE.size() ? BY_TYPE[type] : nullptr;
    return own ? *own : fallback;
}

}  // namespace xoj::interaction
