#include "Element.h"

#include <algorithm>  // for all_of, transform
#include <cmath>      // for ceil, floor, NAN
#include <cstdint>    // for uint32_t
#include <string>     // for string
#include <utility>    // for move

#include <glib.h>  // for gint

#include "util/Point.h"
#include "util/safe_casts.h"                      // for as_unsigned
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

using xoj::util::Rectangle;

Element::Element(ElementType type): type(type) {}

Element::Element(const Element& other) {
    copyCachedSize(other);
    this->type = other.type;
    this->color = other.color;
    this->link = other.link;
    this->extras = other.extras;
}

Element& Element::operator=(const Element& other) {
    if (this == &other) {
        return *this;
    }
    std::scoped_lock lock(this->sizeMutex, other.sizeMutex);
    copyBoundsLocked(other);
    this->type = other.type;
    this->color = other.color;
    this->link = other.link;
    this->extras = other.extras;
    return *this;
}

Element::Element(Element&& other) noexcept {
    copyCachedSize(other);
    this->type = other.type;
    this->color = other.color;
    this->link = other.link;
    this->extras = std::move(other.extras);
}

Element& Element::operator=(Element&& other) noexcept {
    if (this == &other) {
        return *this;
    }
    std::scoped_lock lock(this->sizeMutex, other.sizeMutex);
    copyBoundsLocked(other);
    this->type = other.type;
    this->color = other.color;
    this->link = other.link;
    this->extras = std::move(other.extras);
    return *this;
}

auto Element::copyForOutput() const -> ElementPtr {
    auto copy = clone();
    copy->id = this->id;
    return copy;
}

auto Element::getType() const -> ElementType { return this->type; }

void Element::ensureSizeCalculated() const {
    if (!this->sizeCalculated.load(std::memory_order_acquire)) {
        std::lock_guard lock(this->sizeMutex);
        if (!this->sizeCalculated.load(std::memory_order_relaxed)) {
            calcSize();
            this->sizeCalculated.store(true, std::memory_order_release);
        }
    }
}

auto Element::getBoundingBox() const -> const Rectangle<double>& {
    ensureSizeCalculated();
    return this->boundingBox;
}

auto Element::getSnappedBounds() const -> const Rectangle<double>& {
    ensureSizeCalculated();
    return this->snappedBounds;
}

void Element::scaleWithPage(double factor) { scale(0.0, 0.0, factor, factor, 0.0, false); }

void Element::setColor(Color color) { this->color = color; }

auto Element::getColor() const -> Color { return this->color; }

auto Element::getLink() const -> const LinkTargetPtr& { return this->link; }

void Element::setLink(LinkTargetPtr target) { this->link = std::move(target); }

bool Element::hasLinks() const { return this->link != nullptr; }

void Element::keepLinks(const std::function<bool(const LinkTarget&)>& keep) {
    if (this->link && !keep(*this->link)) {
        this->link = nullptr;
    }
}

auto Element::intersectsArea(double x, double y, double width, double height) const -> bool {
    return this->getBoundingBox().intersects(xoj::util::Rectangle<double>(x, y, width, height)).has_value();
}

auto Element::hasBoundingBoxContaining(double x, double y) const -> bool {
    return Range(this->getBoundingBox()).contains(x, y);
}

void Element::serialize(ObjectOutputStream& out) const {
    out.writeObject("Element");

    out.writeUInt(uint32_t(this->color));
    out.writeString(this->link ? this->link->toClipboardText() : std::string());

    // Only if there are any: without, the data is what it always was
    if (!this->extras.empty()) {
        out.writeObject("Extras");
        out.writeSizeT(this->extras.get().size());
        for (const auto& [name, value]: this->extras.get()) {
            out.writeString(name);
            out.writeString(value);
        }
        out.endObject();
    }

    out.endObject();
}

void Element::readSerialized(ObjectInputStream& in) {
    in.readObject("Element");

    this->color = Color(in.readUInt());
    this->link = linkFromClipboardText(in.readString());

    xoj::Extras::List list;
    if (in.nextObjectIs("Extras")) {
        in.readObject("Extras");
        for (size_t i = in.readSizeT(); i > 0; --i) {
            std::string name = in.readString();
            list.emplace_back(std::move(name), in.readString());
        }
        in.endObject();
    }
    this->extras = xoj::Extras(std::move(list));

    in.endObject();
}

namespace xoj {

auto commonLink(const std::vector<const Element*>& elements) -> std::optional<LinkTargetPtr> {
    std::vector<LinkTargetPtr> links;
    links.reserve(elements.size());
    for (const Element* e: elements) {
        links.push_back(e->getLink());
    }
    return commonTarget(links);
}

auto refElementContainer(const std::vector<ElementPtr>& elements) -> std::vector<Element*> {
    std::vector<Element*> result(elements.size());
    std::transform(elements.begin(), elements.end(), result.begin(), [](auto const& e) { return e.get(); });
    return result;
}

}  // namespace xoj
