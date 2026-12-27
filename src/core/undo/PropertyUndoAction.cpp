#include "PropertyUndoAction.h"

#include <algorithm>  // for min_element
#include <memory>     // for shared_ptr
#include <ranges>     // for reverse
#include <utility>    // for move

#include "model/Element.h"  // for Element
#include "model/XojPage.h"  // for XojPage
#include "util/Assert.h"    // for xoj_assert
#include "util/i18n.h"      // for _

using xoj::kinds::Property;
using xoj::kinds::PropertyMemoryPtr;
using xoj::kinds::PropertyValue;

PropertyUndoAction::PropertyUndoAction(const PageRef& page): UndoAction("PropertyUndoAction") { this->page = page; }

PropertyUndoAction::~PropertyUndoAction() = default;

auto PropertyUndoAction::stateOf(const Element& e, const Property& property) -> State {
    return property.remember ? State(property.remember(e)) : State(property.get(e));
}

auto PropertyUndoAction::same(const State& a, const State& b) -> bool {
    if (const auto* memory = std::get_if<PropertyMemoryPtr>(&a)) {
        return (*memory)->equals(*std::get<PropertyMemoryPtr>(b));
    }
    return a == b;
}

template <class Change>
bool PropertyUndoAction::change(Element& e, const Property& property, Change change) {
    State before = stateOf(e, property);
    if (!change()) {
        return false;
    }
    State after = stateOf(e, property);
    if (same(before, after)) {
        return false;
    }
    this->entries.push_back({&e, &property, std::move(before), std::move(after)});
    return true;
}

auto PropertyUndoAction::set(Element& e, const Property& property, const PropertyValue& value) -> bool {
    return property.set && change(e, property, [&] { return property.set(e, value); });
}

auto PropertyUndoAction::set(Element& e, std::string_view name, const PropertyValue& value) -> bool {
    const Property* property = xoj::kinds::PropertyLookup(name).in(e);
    return property && set(e, *property, value);
}

auto PropertyUndoAction::add(Element& e, const Property& property, double difference) -> bool {
    return property.add && change(e, property, [&] { return property.add(e, difference); });
}

auto PropertyUndoAction::empty() const -> bool { return this->entries.empty(); }

void PropertyUndoAction::setText(std::string text) { this->text = std::move(text); }

void PropertyUndoAction::nameAfter(std::string_view kindId) { this->preferredKind = kindId; }

void PropertyUndoAction::put(const Entry& entry, const State& state) {
    Element& e = *entry.element;
    // A width or the size of a font moves the edges: both have to be drawn
    this->changed = this->changed.unite(Range(e.getBoundingBox()));
    if (const auto* memory = std::get_if<PropertyMemoryPtr>(&state)) {
        (*memory)->restore(e);
    } else {
        [[maybe_unused]] const bool ok = entry.property->set(e, std::get<PropertyValue>(state));
        xoj_assert_message(ok, "a property does not take the value which it gave");
    }
    this->changed = this->changed.unite(Range(e.getBoundingBox()));
}

auto PropertyUndoAction::takeBack(const DocumentWrite&) -> bool {
    this->changed = Range();
    // Several properties of one element may depend on each other: the last one goes first
    for (const Entry& entry: std::views::reverse(this->entries)) {
        put(entry, entry.before);
    }
    return true;
}

auto PropertyUndoAction::repeat(const DocumentWrite&) -> bool {
    this->changed = Range();
    for (const Entry& entry: this->entries) {
        put(entry, entry.after);
    }
    return true;
}

void PropertyUndoAction::tell(Control*) {
    if (!this->changed.empty()) {
        this->page->fireRangeChanged(this->changed);
    }
}

auto PropertyUndoAction::getText() -> std::string {
    if (!this->text.empty()) {
        return this->text;
    }
    const auto rank = [this](const Entry& entry) {
        const bool preferred = xoj::kinds::kindOf(*entry.element).id() == this->preferredKind;
        return std::pair(!preferred, entry.element->getType());
    };
    const auto first = std::ranges::min_element(this->entries, {}, rank);
    return first != this->entries.end() ? _(first->property->undoText) : "";
}
