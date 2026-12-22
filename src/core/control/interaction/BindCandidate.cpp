#include "BindCandidate.h"

#include <span>  // for span

#include "control/ToolEnums.h"   // for TOOL_NONE
#include "model/Element.h"       // for Element
#include "model/Layer.h"         // for Layer
#include "model/Shape.h"         // for Shape
#include "model/ShapeBinding.h"  // for anchoredBoundPoint, bindTargetGeometry, computeAnchor

#include "ElementInteraction.h"  // for interactionFor
#include "PickAt.h"              // for PickLayer, pickAt

namespace xoj::interaction {

std::optional<BindCandidate> findBindCandidate(const Layer& layer, double x, double y, double zoom,
                                               const Shape* exclude, ShapeId otherEndTarget,
                                               xoj::util::Point<double> /*adjacent*/, ShapeId stickyTarget) {
    PickLayer pl;
    const auto view = layer.getElementsView();
    pl.elements.reserve(view.size());
    for (const Element* e: view) {
        if (e == exclude) {
            continue;
        }
        pl.elements.push_back(e);
    }

    const Picked picked = pickAt(std::span(&pl, 1), x, y, HitContext{zoom, TOOL_NONE, HitPurpose::Bind, BIND_SNAP_PX});
    const Element* chosen = picked ? picked.element : nullptr;
    if (!chosen && stickyTarget != 0 && stickyTarget != otherEndTarget) {
        const HitContext hysteresisCtx{zoom, TOOL_NONE, HitPurpose::Bind, BIND_HYSTERESIS_PX};
        for (const Element* e: view) {
            if (!e || e == exclude) {
                continue;
            }
            const auto geom = xoj::shape::bindTargetGeometry(*e);
            if (!geom || geom->id != stickyTarget) {
                continue;
            }
            if (interactionFor(*e).hitTest(*e, x, y, hysteresisCtx).isOutline()) {
                chosen = e;
            }
            break;
        }
    }
    if (!chosen) {
        return std::nullopt;
    }

    const auto geom = xoj::shape::bindTargetGeometry(*chosen);
    if (!geom) {
        return std::nullopt;
    }
    if (otherEndTarget != 0 && geom->id == otherEndTarget) {
        return std::nullopt;
    }

    const xoj::util::Point<double> anchor = xoj::shape::computeAnchor(*chosen, {x, y});
    const xoj::util::Point<double> landing = xoj::shape::anchoredBoundPoint(*chosen, anchor);
    return BindCandidate{chosen, geom->id, geom->centre, landing, anchor};
}

}  // namespace xoj::interaction
