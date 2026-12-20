/*
 * Xournal++
 *
 * Finding the closed shape an arrow or line end would bind to. Thin wrapper over pickAt() with HitPurpose::Bind.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include "model/ShapeTypes.h"  // for ShapeId
#include "util/Point.h"        // for Point

#include "HitResult.h"  // for BIND_SNAP_PX

class Layer;
class Shape;

namespace xoj::interaction {

struct BindCandidate {
    const Shape* target = nullptr;
    xoj::util::Point<double> landing;
};

/**
 * The closed shape an end at (x, y) would bind to: pointer inside it, or within BIND_SNAP_PX / zoom of its outline.
 * Nearest outline wins, then topmost; an opaque fill hides shapes behind it (pickAt's occlusion rule).
 * `exclude` is skipped entirely (e.g. the linear shape being dragged). If the winning shape has id `otherEndTarget`
 * (when nonzero), returns nullopt so a shape never binds both ends to the same target without piercing through it.
 */
std::optional<BindCandidate> findBindCandidate(const Layer& layer, double x, double y, double zoom,
                                               const Shape* exclude, ShapeId otherEndTarget,
                                               xoj::util::Point<double> adjacent);

}  // namespace xoj::interaction
