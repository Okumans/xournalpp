#include "Layer.h"

#include <algorithm>  // for stable_sort, remove
#include <cstddef>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glib.h>  // for g_warning

#include "model/Element.h"  // for Element, Element::Index, Element::Inval...
#include "model/ElementInsertionPosition.h"
#include "model/ElementWatcher.h"  // for ElementWatcher
#include "util/Assert.h"      // for xoj_assert
#include "util/Stacktrace.h"  // for Stacktrace
#include "util/safe_casts.h"

Layer::Layer() = default;

Layer::~Layer() { dismissWatchers(); }

auto Layer::clone() const -> Layer* {
    auto* layer = new Layer();

    if (hasName()) {
        layer->setName(getName());
    }
    layer->setVisible(isVisible());
    layer->setExtras(this->extras);

    for (auto const& e: this->elements) {
        layer->addElement(e->clone());
    }

    return layer;
}

void Layer::addElement(ElementPtr e) {
    if (e == nullptr) {
        g_warning("addElement(nullptr)!");
        Stacktrace::printStacktrace();
        return;
    }

    this->elements.emplace_back(std::move(e));
}

void Layer::insertElement(ElementPtr e, Element::Index pos) {
    if (e == nullptr) {
        g_warning("insertElement(nullptr)!");
        Stacktrace::printStacktrace();
        return;
    }

    // prevent crash, even if this never should happen,
    // but there was a bug before which cause this error
    if (pos < 0) {
        pos = 0;
    }

    // If the element should be inserted at the top
    if (pos >= static_cast<int>(this->elements.size())) {
        this->elements.push_back(std::move(e));
    } else {
        this->elements.insert(this->elements.begin() + pos, std::move(e));
    }
}

auto Layer::indexOf(const Element* e) const -> Element::Index {
    for (unsigned int i = 0; i < this->elements.size(); i++) {
        if (this->elements[i].get() == e) {
            return i;
        }
    }

    return Element::InvalidIndex;
}

auto Layer::removeElement(const Element* e) -> InsertionPosition {
    for (unsigned int i = 0; i < this->elements.size(); i++) {
        if (e == this->elements[i].get()) {
            tellLeaving(std::span(&e, 1));
            auto res = std::move(this->elements[i]);
            this->elements.erase(this->elements.begin() + i);
            return InsertionPosition{std::move(res), i};
        }
    }

    g_warning("Could not remove element %p from layer %p, it's not on the layer!", e, this);
    Stacktrace::printStacktrace();
    return InsertionPosition{nullptr, Element::InvalidIndex};
}

auto Layer::removeElementAt(const Element* e, Element::Index pos) -> InsertionPosition {
    if (pos >= 0 && as_unsigned(pos) < elements.size() && this->elements[as_unsigned(pos)].get() == e) {
        tellLeaving(std::span(&e, 1));
        auto iter = std::next(this->elements.begin(), pos);
        auto res = std::move(*iter);
        this->elements.erase(iter);
        return InsertionPosition{std::move(res), pos};
    }
    return removeElement(e);
}

auto Layer::removeElementsAt(InsertionOrderRef const& elts) -> InsertionOrder {
    // Where they are, looked up at once for all of them if one is not where it is said to be
    std::unordered_map<const Element*, Element::Index> places;
    std::vector<Element::Index> found;
    std::vector<const Element*> leaving;
    found.reserve(elts.size());
    leaving.reserve(elts.size());
    for (auto&& [e, p]: elts) {
        xoj_assert(e);
        auto pos = p;
        if (pos < 0 || as_unsigned(pos) >= elements.size() || elements[as_unsigned(pos)].get() != e) {
            if (places.empty()) {
                places.reserve(elements.size());
                for (size_t i = 0; i < elements.size(); ++i) {
                    places.emplace(elements[i].get(), static_cast<Element::Index>(i));
                }
            }
            const auto it = places.find(e);
            if (it == places.end()) {
                g_warning("Could not remove element from layer, it's not on the layer!");
                Stacktrace::printStacktrace();
                continue;
            }
            pos = it->second;
        }
        found.push_back(pos);
        leaving.push_back(e);
    }
    tellLeaving(leaving);

    InsertionOrder res;
    res.reserve(found.size());
    for (const auto pos: found) {
        if (auto& e = elements[as_unsigned(pos)]) {  // named twice otherwise
            res.emplace_back(std::move(e), pos);
        }
    }
    this->elements.erase(std::remove(this->elements.begin(), this->elements.end(), nullptr), this->elements.end());
    return res;
}

void Layer::insertElements(InsertionOrder elts) {
    std::stable_sort(elts.begin(), elts.end());
    size_t left = elts.size();
    size_t src = this->elements.size();
    this->elements.resize(src + left);
    // From the top down, so that only what lies above the lowest new element moves, and each only once
    for (size_t dst = this->elements.size(); left > 0; --dst) {
        auto& [e, pos] = elts[left - 1];
        if (src == 0 || (pos >= 0 && as_unsigned(pos) >= dst - 1)) {
            this->elements[dst - 1] = std::move(e);
            --left;
        } else {
            this->elements[dst - 1] = std::move(this->elements[--src]);
        }
    }
}

auto Layer::replaceElement(const Element* old, ElementPtr replacement) -> ElementPtr {
    auto [removed, pos] = removeElement(old);
    if (removed) {
        insertElement(std::move(replacement), pos);
    } else {
        addElement(std::move(replacement));
    }
    return std::move(removed);
}

auto Layer::moveElementsTo(Layer& target, const InsertionOrderRef& places) -> InsertionOrderRef {
    std::unordered_map<const Element*, Element::Index> destinations;
    InsertionOrderRef wanted;
    wanted.reserve(places.size());
    for (const auto& [e, pos]: places) {
        destinations.emplace(e, pos);
        wanted.emplace_back(e);  // Where it is on this layer is looked up
    }

    InsertionOrder moved = removeElementsAt(wanted);
    InsertionOrderRef origins = refInsertionOrder(moved);
    for (auto& [e, pos]: moved) {
        pos = destinations.at(e.get());
    }
    target.insertElements(std::move(moved));
    return origins;
}

auto Layer::clearNoFree() -> std::vector<ElementPtr> {
    tellLeaving(getElementsView().clone());
    return std::exchange(this->elements, {});
}

void Layer::addWatcher(ElementWatcher* watcher) { this->watchers.push_back(watcher); }

void Layer::removeWatcher(ElementWatcher* watcher) { std::erase(this->watchers, watcher); }

void Layer::dismissWatchers() {
    while (!this->watchers.empty()) {
        auto* watcher = this->watchers.back();
        this->watchers.pop_back();
        watcher->layerGoes();
    }
}

void Layer::tellLeaving(std::span<const Element* const> leaving) const {
    if (this->watchers.empty() || leaving.empty()) {
        return;
    }
    // One which is told may remove itself or another one
    for (auto* watcher: std::vector(this->watchers)) {
        if (std::find(this->watchers.begin(), this->watchers.end(), watcher) != this->watchers.end()) {
            watcher->elementsLeave(leaving);
        }
    }
}

auto Layer::isAnnotated() const -> bool { return !this->elements.empty(); }

/**
 * @return true if the layer is visible
 */
auto Layer::isVisible() const -> bool { return visible; }

/**
 * @return true if the layer is visible
 */
void Layer::setVisible(bool visible) { this->visible = visible; }

auto Layer::getElements() -> const std::vector<ElementPtr>& { return this->elements; }

auto Layer::getElementsView() const -> xoj::util::PointerContainerView<std::vector<ElementPtr>> {
    return this->elements;
}


auto Layer::hasName() const -> bool { return name.has_value(); }

auto Layer::getName() const -> std::string { return name.value_or(""); }

void Layer::setName(const std::string& newName) { this->name = newName; }

void Layer::resetName() { this->name.reset(); }
