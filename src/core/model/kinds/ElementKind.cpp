#include "ElementKind.h"

#include <algorithm>  // for find
#include <array>      // for array
#include <atomic>     // for atomic
#include <cstddef>    // for size_t
#include <utility>    // for move

#include "util/Assert.h"  // for xoj_assert_message

#include "BuiltInKinds.h"    // for strokeKind, ...
#include "PropertyValues.h"  // for numberIn

namespace xoj::kinds {

namespace {
class UnknownKind final: public ElementKind {
public:
    std::string_view id() const override { return "unknown"; }
    std::string undoText(UndoVerb) const override { return {}; }
    std::span<const Property> properties() const override { return {}; }
};

constexpr std::size_t MOST_KINDS = 16;
/// The kinds by the type of the element. A new kind is one line here (or one call of registerKind())
struct Table: std::array<std::atomic<const ElementKind*>, MOST_KINDS> {
    Table() {
        for (auto& kind: *this) {
            kind = nullptr;
        }
        auto& kinds = *this;
        kinds[ELEMENT_STROKE] = &strokeKind();
        kinds[ELEMENT_IMAGE] = &imageKind();
        kinds[ELEMENT_TEXIMAGE] = &formulaKind();
        kinds[ELEMENT_TEXT] = &textKind();
        kinds[ELEMENT_LINK] = &linkKind();
        kinds[ELEMENT_SHAPE] = &shapeKind();
    }
};
Table& table() {
    static Table kinds;
    return kinds;
}
}  // namespace

std::string ElementKind::searchText(const Element&) const { return {}; }

std::optional<xoj::shape::BindTargetGeometry> ElementKind::bindTarget(const Element&) const { return std::nullopt; }

std::optional<std::string> ElementKind::plainText(const Element&) const { return std::nullopt; }

std::vector<XojPdfRectangle> ElementKind::findText(const Element&, const std::string&) const { return {}; }

ElementKind::Replaced ElementKind::replaceText(Element&, const std::string&, const std::string&) const { return {}; }

ElementPtr ElementKind::make(Values&, std::string& problem) const {
    problem = "a new " + std::string(id()) + " cannot be made from properties";
    return nullptr;
}

std::string_view ElementKind::styleTool(const Element&) const { return "pen"; }

const Property* ElementKind::find(std::string_view property) const {
    const auto all = properties();
    const auto it = std::ranges::find(all, property, &Property::name);
    return it == all.end() ? nullptr : &*it;
}

const ElementKind& kindOf(const Element& e) {
    static const UnknownKind unknown;
    const auto type = static_cast<std::size_t>(e.getType());
    const ElementKind* kind = type < MOST_KINDS ? table()[type].load(std::memory_order_acquire) : nullptr;
    xoj_assert_message(kind, "an element of a kind which is not registered");
    return kind ? *kind : unknown;
}

std::vector<const ElementKind*> allKinds() {
    std::vector<const ElementKind*> result;
    for (const auto& entry: table()) {
        if (const ElementKind* kind = entry.load(std::memory_order_acquire)) {
            result.push_back(kind);
        }
    }
    return result;
}

const ElementKind* findKind(std::string_view id) {
    for (const auto& entry: table()) {
        const ElementKind* kind = entry.load(std::memory_order_acquire);
        if (kind && kind->id() == id) {
            return kind;
        }
    }
    return nullptr;
}

ElementPtr makeElement(const ElementKind& kind, Values values, std::string& problem) {
    ElementPtr e = kind.make(values, problem);
    if (!e) {
        return nullptr;
    }
    const auto quoted = [](std::string_view name) { return "\"" + std::string(name) + "\""; };
    // In the order of the table: the opacity of a fill needs the fill
    for (const Property& p: kind.properties()) {
        const auto it = values.find(p.name);
        if (it == values.end() || (p.applies && !p.applies(*e))) {
            continue;
        }
        if (!p.set || !p.set(*e, it->second)) {
            problem = p.set ? "this is no value for " + quoted(p.name) : quoted(p.name) + " can only be read";
            return nullptr;
        }
        values.erase(it);
    }
    const auto& box = e->getSnappedBounds();
    double to[] = {box.x, box.y};
    for (const size_t i: {0, 1}) {
        if (const auto it = values.find(i == 0 ? "x" : "y"); it != values.end()) {
            const auto number = numberIn(it->second);
            if (!number) {
                problem = quoted(it->first) + " must be a number";
                return nullptr;
            }
            to[i] = *number;
            values.erase(it);
        }
    }
    if (!values.empty()) {
        problem =
                "such a " + std::string(kind.id()) + " has no " + quoted(values.begin()->first) + " which could be set";
        return nullptr;
    }
    e->move(to[0] - box.x, to[1] - box.y);
    return e;
}

xoj::util::Registration registerKind(ElementType type, const ElementKind& kind) {
    const auto index = static_cast<std::size_t>(type);
    const ElementKind* none = nullptr;
    if (index >= MOST_KINDS || !table()[index].compare_exchange_strong(none, &kind)) {
        xoj_assert_message(false, "registerKind: the type is taken, or too large");
        return {};
    }
    return xoj::util::Registration([index] { table()[index] = nullptr; });
}

const Property* PropertyLookup::in(const ElementKind& k, const Element& e) {
    if (&k != this->kind) {
        this->kind = &k;
        this->property = k.find(this->name);
    }
    const Property* p = this->property;
    return p && (!p->applies || p->applies(e)) ? p : nullptr;
}

const Property* PropertyLookup::in(const Element& e) { return in(kindOf(e), e); }

std::optional<PropertyValue> getProperty(const Element& e, std::string_view name) {
    const Property* p = PropertyLookup(name).in(e);
    return p ? std::optional(p->get(e)) : std::nullopt;
}

bool setProperty(Element& e, std::string_view name, const PropertyValue& value) {
    const Property* p = PropertyLookup(name).in(e);
    return p && p->set && p->set(e, value);
}

Offer offerOf(const Property& p, const Element& e) {
    if (p.offer) {
        return p.offer(e);
    }
    return p.change == Change::NO ? Offer::NO : Offer::YES;
}

}  // namespace xoj::kinds
