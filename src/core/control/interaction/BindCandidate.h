/*
 * Xournal++
 *
 * Finding the bindable element (closed shape or standalone Text) an arrow or line end would bind to. Thin wrapper
 * over pickAt() with HitPurpose::Bind.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include "model/ShapeTypes.h"  // for ShapeId
#include "util/Point.h"        // for Point

class Element;
class Layer;
class Shape;

namespace xoj::interaction {

struct BindCandidate {
    const Element* target = nullptr;
    ShapeId targetId = 0;
    xoj::util::Point<double> targetCentre;
    xoj::util::Point<double> landing;
};

/**
 * The element (closed shape or non-empty Text) an end at (x, y) would bind to: within BIND_SNAP_PX / zoom of a closed
 * shape's border band, or inside / within BIND_SNAP_PX / zoom of a Text's padded box.
 * Nearest outline wins, then topmost; an opaque fill hides shapes behind it (pickAt's occlusion rule).
 * `exclude` is skipped entirely (e.g. the linear shape being dragged). If the winning element has id `otherEndTarget`
 * (when nonzero), returns nullopt so a shape never binds both ends to the same target without piercing through it.
 */
std::optional<BindCandidate> findBindCandidate(const Layer& layer, double x, double y, double zoom,
                                               const Shape* exclude, ShapeId otherEndTarget,
                                               xoj::util::Point<double> adjacent);

}  // namespace xoj::interaction
