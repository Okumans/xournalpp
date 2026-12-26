/*
 * Xournal++
 *
 * Tracks linear shapes bound to selected closed shapes so they follow live during selection gestures
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>     // for function
#include <memory>         // for unique_ptr
#include <span>           // for span
#include <unordered_map>  // for unordered_map
#include <unordered_set>  // for unordered_set
#include <vector>         // for vector

#include "model/ElementHolder.h"   // for ElementHolder
#include "model/ElementWatcher.h"  // for ElementWatcher
#include "model/ShapeBinding.h"    // for BindingTargets, LayerBindingTargets
#include "model/ShapeTypes.h"      // for ShapeId
#include "util/Point.h"            // for Point
#include "util/Range.h"            // for Range

class Document;
class Element;
class Layer;
class Shape;

/// A copy of a selected element as it is shown now, while a gesture moves it
using ShownCopy = std::function<std::unique_ptr<Element>(const Element&)>;

/// BindingTargets that resolves selected closed shapes and Texts from copies as they are shown first, falling back to
/// the layer. Selected closed shapes with opacity == 0 (or missing from clones) return nullptr instead of stale layer
/// entries.
class SelectionBindingTargets final: public xoj::shape::BindingTargets {
public:
    SelectionBindingTargets(const Layer& layer, std::span<const Element* const> selected, const ShownCopy& shown);
    const Element* find(ShapeId id) const override;

private:
    xoj::shape::LayerBindingTargets layerTargets;
    std::unordered_set<ShapeId> selectedIds;
    std::unordered_map<ShapeId, std::unique_ptr<Element>> clones;
};

/// Bound linear shapes outside an active selection that must follow it live during a gesture.
/// Callers must hold the document lock around update() and restore().
/// It changes the arrows on their layer. Who saves the document meanwhile gets them as they were at the press, like the
/// selected elements, which only a release changes.
class BindingFollower final: private ElementHolder, private ElementWatcher {
public:
    /// Collects linear shapes on `layer`, not in `selected`, that have at least one end bound to a selected closed
    /// shape, and snapshots their press-time points so restore() can put them back if the selection leaves the page.
    /// @param document the one of the layer; nullptr in tests of the follower alone
    BindingFollower(Layer& layer, std::span<const Element* const> selected, Document* document = nullptr);
    ~BindingFollower();
    BindingFollower(const BindingFollower&) = delete;
    BindingFollower& operator=(const BindingFollower&) = delete;

    /// Reroutes followers against the selected targets as they are shown.
    /// Returns the union of old and new bounding boxes of changed followers.
    Range update(const ShownCopy& shown);

    /// Restores every follower to its press-time points.
    /// Returns the union of old and new bounding boxes of changed followers.
    Range restore();

    bool empty() const;

private:
    struct FollowerEntry {
        Shape* shape = nullptr;
        std::vector<xoj::util::Point<double>> originalPoints;
    };

    InsertionOrder copyHeldElements(const Layer*) const override { return {}; }
    std::vector<Replacement> copyReplacements(const Layer* layer) const override;
    void elementsLeave(std::span<const Element* const> elements) override;
    void layerGoes() override;

    Layer* layer = nullptr;
    Document* document = nullptr;
    std::vector<const Element*> selectedElements;
    std::vector<FollowerEntry> followers;
};
