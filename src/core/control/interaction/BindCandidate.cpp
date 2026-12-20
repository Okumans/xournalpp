#include "BindCandidate.h"

#include <span>  // for span

#include "control/ToolEnums.h"   // for TOOL_NONE
#include "model/Element.h"       // for Element
#include "model/Layer.h"         // for Layer
#include "model/Shape.h"         // for Shape
#include "model/ShapeBinding.h"  // for boundPoint

#include "PickAt.h"  // for PickLayer, pickAt

namespace xoj::interaction {

std::optional<BindCandidate> findBindCandidate(const Layer& layer, double x, double y, double zoom,
                                               const Shape* exclude, ShapeId otherEndTarget,
                                               xoj::util::Point<double> adjacent) {
    PickLayer pl;
    const auto view = layer.getElementsView();
    pl.elements.reserve(view.size());
    for (const Element* e: view) {
        if (e == exclude) {
            continue;
        }
        pl.elements.push_back(e);
    }

    const Picked picked = pickAt(std::span(&pl, 1), x, y, HitContext{zoom, TOOL_NONE, HitPurpose::Bind});
    if (!picked || picked.element->getType() != ELEMENT_SHAPE) {
        return std::nullopt;
    }

    const auto* target = static_cast<const Shape*>(picked.element);
    if (!target->isClosed()) {
        return std::nullopt;
    }
    if (otherEndTarget != 0 && target->getId() == otherEndTarget) {
        return std::nullopt;
    }

    return BindCandidate{target, xoj::shape::boundPoint(*target, adjacent)};
}

}  // namespace xoj::interaction
