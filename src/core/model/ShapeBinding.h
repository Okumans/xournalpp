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

#include <optional>       // for optional
#include <unordered_map>  // for unordered_map
#include <utility>        // for pair
#include <vector>         // for vector

#include "util/Matrix.h"     // for Matrix
#include "util/Point.h"      // for Point
#include "util/Range.h"      // for Range
#include "util/Rectangle.h"  // for Rectangle

#include "ShapeGeometry.h"  // for OutlinePath
#include "ShapeTypes.h"     // for ShapeId

class Element;
class Layer;
class Shape;

namespace xoj::shape {

/// How far a bound end stays from its target, in page units (so it prints the same at any zoom), beyond the outer
/// edge of the target's stroke: BINDING_GAP + the target's stroke width / 2, measured from the outline's centreline
constexpr double BINDING_GAP = 4.0;

/// Padding added around a standalone Text element's selection bounds when forming its binding box.
constexpr double TEXT_BINDING_PAD = 4.0;

/// Unified geometry of any bindable element (closed Shape, non-empty Text, TexImage, or sized Image).
struct BindTargetGeometry {
    ShapeId id = 0;
    OutlinePath outline;
    xoj::util::Point<double> centre;
    double strokeWidth = 0.0;
    double halfWidth = 0.0;
    double halfHeight = 0.0;
    double angle = 0.0;
};

/// Returns the binding geometry of an element whose kind has one (ElementKind::bindTarget()): a closed Shape
/// (opacity > 0), non-empty Text, loaded TexImage or sized Image
std::optional<BindTargetGeometry> bindTargetGeometry(const Element& e);

/// The geometry of an element which is bound to at a box: `localRect`, `pad` larger on every side, as `m` places it.
/// Nothing for id 0 or an empty box
std::optional<BindTargetGeometry> rectBindTarget(ShapeId id, const xoj::util::Matrix& m,
                                                 const xoj::util::Rectangle<double>& localRect, double pad);

/**
 * Projects `cursorPos` onto the closest point on `target`'s outline and returns normalized coordinates (u, v) in
 * `target`'s unrotated local frame (relative to `centre`, divided by `(halfWidth, halfHeight)`).
 */
xoj::util::Point<double> computeAnchor(const Element& target, xoj::util::Point<double> cursorPos);

/**
 * Where an anchored bound end lies: reconstructs the anchor point in world coordinates, snaps to the closest point on
 * `target`'s outline, and steps outward along its outward normal until it is BINDING_GAP + strokeWidth / 2 away.
 */
xoj::util::Point<double> anchoredBoundPoint(const Element& target, xoj::util::Point<double> anchor);

/**
 * Where an end bound to `target` lies: on the ray from `from` towards the target's centre, where it crosses the
 * target's outline (the flattened outline path, so rotation and round corners come for free), moved away from the
 * target along that ray until it is BINDING_GAP + the target's stroke width / 2 away from the outline.
 * If `from` lies inside the target, the crossing on the far side of the centre from `from` is used (and the end
 * stays outside, on that side); if `from` is the centre, `fallbackDir` gives the direction.
 * An element that is not bindable gives `from`.
 */
xoj::util::Point<double> boundPoint(const Element& target, xoj::util::Point<double> from,
                                    xoj::util::Point<double> fallbackDir = {1, 0});
xoj::util::Point<double> boundPoint(const Shape& target, xoj::util::Point<double> from,
                                    xoj::util::Point<double> fallbackDir = {1, 0});

/// Finds binding targets by id. A layer scan by default; SelectionBindingTargets also sees transformed clones.
class BindingTargets {
public:
    virtual ~BindingTargets() = default;
    /// nullptr = the target is not there: a binding to it is dormant
    virtual const Element* find(ShapeId id) const = 0;
};

/// The bindable elements of one layer (closed shapes with opacity > 0, non-empty Text), as the layer was built
class LayerBindingTargets final: public BindingTargets {
public:
    explicit LayerBindingTargets(const Layer& layer);
    const Element* find(ShapeId id) const override;

private:
    std::unordered_map<ShapeId, const Element*> byId;
};

/// The bindable elements of a set of elements, e.g. a copied selection, which is not on any layer
class ElementBindingTargets final: public BindingTargets {
public:
    explicit ElementBindingTargets(const std::vector<const Element*>& elements);
    const Element* find(ShapeId id) const override;

private:
    std::unordered_map<ShapeId, const Element*> byId;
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

/// Where shapes were before reroute() moved them
using OldPoints = std::vector<std::pair<Shape*, std::vector<xoj::util::Point<double>>>>;

/// reroute() for every linear shape on the layer; returns the union of the changed shapes' old and new extents. The
/// caller holds the document lock.
/// @param old if given, what has moved is noted here with the points it had
Range rerouteBindings(Layer& layer, const BindingTargets& targets, OldPoints* old = nullptr);
/// The same with the elements of the layer itself as targets
Range rerouteBindings(Layer& layer, OldPoints* old = nullptr);

/// Clears every binding of `shapes` whose target is not in `targets` (dormant), e.g. before copying
void dropDormant(const std::vector<Shape*>& shapes, const BindingTargets& targets);

}  // namespace xoj::shape
