#include "BindingFollower.h"

#include <algorithm>      // for find
#include <unordered_set>  // for unordered_set
#include <utility>        // for move

#include "model/Document.h"                    // for Document
#include "model/Element.h"                     // for Element, ELEMENT_SHAPE
#include "model/Layer.h"                       // for Layer
#include "model/Shape.h"                       // for Shape
#include "model/ShapeBinding.h"                // for bindTargetGeometry
#include "model/ShapeTypes.h"                  // for ShapeEnd, ShapeId

SelectionBindingTargets::SelectionBindingTargets(const Layer& layer, std::span<const Element* const> selected,
                                                 const ShownCopy& shown):
        layerTargets(layer) {
    for (const Element* e: selected) {
        if (!e) {
            continue;
        }
        const ShapeId id = e->getBindingId();
        if (id == 0) {
            continue;
        }
        this->selectedIds.insert(id);
        auto cloned = shown(*e);
        if (xoj::shape::bindTargetGeometry(*cloned).has_value()) {
            this->clones.emplace(id, std::move(cloned));
        }
    }
}

auto SelectionBindingTargets::find(ShapeId id) const -> const Element* {
    if (const auto it = this->clones.find(id); it != this->clones.end()) {
        return it->second.get();
    }
    if (this->selectedIds.contains(id)) {
        return nullptr;
    }
    return this->layerTargets.find(id);
}

BindingFollower::BindingFollower(Layer& layer, std::span<const Element* const> selected, Document* document):
        layer(&layer), document(document), selectedElements(selected.begin(), selected.end()) {
    std::unordered_set<const Element*> selectedPtrs(selected.begin(), selected.end());
    std::unordered_set<ShapeId> targetIds;
    for (const Element* e: selected) {
        if (!e) {
            continue;
        }
        if (const ShapeId id = e->getBindingId(); id != 0) {
            targetIds.insert(id);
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

    // Now that it is complete: others may ask it at once
    layer.addWatcher(this);
    if (document) {
        document->addElementHolder(this);
    }
}

BindingFollower::~BindingFollower() {
    if (this->document) {
        this->document->removeElementHolder(this);
    }
    if (this->layer) {
        this->layer->removeWatcher(this);
    }
}

auto BindingFollower::copyReplacements(const Layer* layer) const -> std::vector<Replacement> {
    std::vector<Replacement> replacements;
    if (layer != this->layer) {
        return replacements;
    }
    for (const FollowerEntry& entry: this->followers) {
        if (entry.shape->getPoints() != entry.originalPoints) {
            auto copy = entry.shape->clone();
            static_cast<Shape&>(*copy).setPoints(entry.originalPoints);
            replacements.push_back({entry.shape, std::move(copy)});
        }
    }
    return replacements;
}

void BindingFollower::elementsLeave(std::span<const Element* const> elements) {
    std::erase_if(this->followers, [&](const FollowerEntry& entry) {
        if (std::find(elements.begin(), elements.end(), entry.shape) == elements.end()) {
            return false;
        }
        entry.shape->setPoints(entry.originalPoints);  // as it is without the gesture
        return true;
    });
}

void BindingFollower::layerGoes() {
    restore();
    this->followers.clear();
    this->layer = nullptr;
}

auto BindingFollower::update(const ShownCopy& shown) -> Range {
    if (this->followers.empty() || !this->layer) {
        return {};
    }
    SelectionBindingTargets targets(*this->layer, this->selectedElements, shown);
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
