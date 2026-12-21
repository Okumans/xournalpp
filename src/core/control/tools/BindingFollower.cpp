#include "BindingFollower.h"

#include <unordered_set>  // for unordered_set
#include <utility>        // for move

#include "control/tools/SelectionTransform.h"  // for SelectionTransform
#include "model/Element.h"                     // for Element, ELEMENT_SHAPE
#include "model/Layer.h"                       // for Layer
#include "model/Shape.h"                       // for Shape
#include "model/ShapeTypes.h"                  // for ShapeEnd, ShapeId

SelectionBindingTargets::SelectionBindingTargets(const Layer& layer, std::span<const Element* const> selected,
                                                 const SelectionTransform& t):
        layerTargets(layer) {
    for (const Element* e: selected) {
        if (!e || e->getType() != ELEMENT_SHAPE) {
            continue;
        }
        const auto* s = static_cast<const Shape*>(e);
        if (!s->isClosed() || s->getId() == 0) {
            continue;
        }
        this->selectedIds.insert(s->getId());
        auto cloned = e->clone();
        t.apply(*cloned);
        std::unique_ptr<Shape> shapeClone(static_cast<Shape*>(cloned.release()));
        if (shapeClone->getStyle().opacity > 0.0) {
            this->clones.emplace(shapeClone->getId(), std::move(shapeClone));
        }
    }
}

auto SelectionBindingTargets::find(ShapeId id) const -> const Shape* {
    if (const auto it = this->clones.find(id); it != this->clones.end()) {
        return it->second.get();
    }
    if (this->selectedIds.contains(id)) {
        return nullptr;
    }
    return this->layerTargets.find(id);
}

BindingFollower::BindingFollower(Layer& layer, std::span<const Element* const> selected):
        layer(&layer), selectedElements(selected.begin(), selected.end()) {
    std::unordered_set<const Element*> selectedPtrs(selected.begin(), selected.end());
    std::unordered_set<ShapeId> targetIds;
    for (const Element* e: selected) {
        if (!e || e->getType() != ELEMENT_SHAPE) {
            continue;
        }
        const auto* s = static_cast<const Shape*>(e);
        if (s->isClosed() && s->getId() != 0) {
            targetIds.insert(s->getId());
        }
    }
    if (targetIds.empty()) {
        return;
    }

    for (const ElementPtr& e: layer.getElements()) {
        if (!e || e->getType() != ELEMENT_SHAPE || selectedPtrs.contains(e.get())) {
            continue;
        }
        auto* s = static_cast<Shape*>(e.get());
        if (s->isClosed()) {
            continue;
        }
        const ShapeId startId = s->getBinding(ShapeEnd::Start).target;
        const ShapeId endId = s->getBinding(ShapeEnd::End).target;
        if (targetIds.contains(startId) || targetIds.contains(endId)) {
            this->followers.push_back({s, s->getPoints()});
        }
    }
}

auto BindingFollower::update(const SelectionTransform& t) -> Range {
    if (this->followers.empty() || !this->layer) {
        return {};
    }
    SelectionBindingTargets targets(*this->layer, this->selectedElements, t);
    Range changed;
    for (FollowerEntry& entry: this->followers) {
        const Range before(entry.shape->getBoundingBox());
        if (xoj::shape::reroute(*entry.shape, targets)) {
            changed = changed.unite(before).unite(Range(entry.shape->getBoundingBox()));
        }
    }
    return changed;
}

auto BindingFollower::restore() -> Range {
    Range changed;
    for (FollowerEntry& entry: this->followers) {
        if (entry.shape->getPoints() == entry.originalPoints) {
            continue;
        }
        const Range before(entry.shape->getBoundingBox());
        entry.shape->setPoints(entry.originalPoints);
        changed = changed.unite(before).unite(Range(entry.shape->getBoundingBox()));
    }
    return changed;
}

bool BindingFollower::empty() const { return this->followers.empty(); }
