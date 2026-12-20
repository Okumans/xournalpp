/*
 * Xournal++
 *
 * Where a bound end of an arrow or a line lies. Pure geometry, no GTK.
 *
 * A binding is stored on the linear shape, by the id of its target (see ShapeBinding). The bound end is derived state:
 * a pure function of the target's geometry and of the neighbouring free point, so it is recomputed whenever the target
 * changes, and undoing the change of the target gives back the old end without a record of its own.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include "util/Point.h"  // for Point
#include "util/Range.h"  // for Range

#include "ShapeTypes.h"  // for ShapeId

class Element;
class Layer;
class Shape;

namespace xoj::shape {

/// How far a bound end stays from its target, in page units (so it prints the same at any zoom), beyond the outer
/// edge of the target's stroke: BINDING_GAP + the target's stroke width / 2, measured from the outline's centreline
constexpr double BINDING_GAP = 4.0;

/**
 * Where an end bound to `target` lies: on the ray from `from` towards the target's centre, where it crosses the
 * target's outline (the flattened outline path, so rotation and round corners come for free), moved away from the
 * target along that ray until it is BINDING_GAP + the target's stroke width / 2 away from the outline.
 * If `from` lies inside the target, the crossing on the far side of the centre from `from` is used (and the end
 * stays outside, on that side); if `from` is the centre, `fallbackDir` gives the direction.
 * A target that is not a closed shape gives `from`.
 */
xoj::util::Point<double> boundPoint(const Shape& target, xoj::util::Point<double> from,
                                    xoj::util::Point<double> fallbackDir = {1, 0});

/// Finds binding targets by id. A layer scan by default; Task 6 adds one that also sees transformed selection clones.
class BindingTargets {
public:
    virtual ~BindingTargets() = default;
    /// nullptr = the target is not there: a binding to it is dormant
    virtual const Shape* find(ShapeId id) const = 0;
};

/// The closed shapes of one layer that can be bound to (opacity > 0), as the layer was when this was built
class LayerBindingTargets final: public BindingTargets {
public:
    explicit LayerBindingTargets(const Layer& layer);
    const Shape* find(ShapeId id) const override;

private:
    std::unordered_map<ShapeId, const Shape*> byId;
};

/// The closed shapes (opacity > 0) of a set of elements, e.g. a copied selection, which is not on any layer
class ElementBindingTargets final: public BindingTargets {
public:
    explicit ElementBindingTargets(const std::vector<const Element*>& elements);
    const Shape* find(ShapeId id) const override;

private:
    std::unordered_map<ShapeId, const Shape*> byId;
};

/**
 * Recomputes the bound ends of `linear` from its targets; returns whether a point changed.
 *  - One end bound: it is computed from the adjacent point (the other end of a two-point shape, the next point of a
 *    longer one).
 *  - Both ends of a two-point shape bound: each end lies on the segment between the two target centres.
 * So a bound end never depends on itself, and rerouting twice is a no-op. An end whose target is not found keeps its
 * point and its binding (dormant), and counts as free for the other end.
 */
bool reroute(Shape& linear, const BindingTargets& targets);

/// reroute() for every linear shape on the layer; returns the union of the changed shapes' old and new extents. The
/// caller holds the document lock.
Range rerouteBindings(Layer& layer, const BindingTargets& targets);

/// Clears every binding of `shapes` whose target is not in `targets` (dormant), e.g. before copying
void dropDormant(const std::vector<Shape*>& shapes, const BindingTargets& targets);

}  // namespace xoj::shape
