#include "PageHandler.h"

#include "PageListener.h"  // for PageListener

namespace xoj::util {
template <class T>
class Rectangle;
}  // namespace xoj::util

using xoj::util::Rectangle;

PageHandler::PageHandler() = default;

PageHandler::~PageHandler() = default;

void PageHandler::addListener(PageListener* l) { this->listeners.add(l); }

void PageHandler::removeListener(PageListener* l) { this->listeners.remove(l); }

void PageHandler::fireRectChanged(Rectangle<double>& rect) {
    this->listeners.tell([&](PageListener& pl) { pl.rectChanged(rect); });
}

void PageHandler::fireRangeChanged(Range& range) {
    this->listeners.tell([&](PageListener& pl) { pl.rangeChanged(range); });
}

void PageHandler::fireElementChanged(const Element* elem) {
    this->listeners.tell([&](PageListener& pl) { pl.elementChanged(elem); });
}

void PageHandler::fireElementsChanged(const std::vector<const Element*>& elements, Range range) {
    this->listeners.tell([&](PageListener& pl) { pl.elementsChanged(elements, range); });
}

void PageHandler::firePageChanged() {
    this->listeners.tell([&](PageListener& pl) { pl.pageChanged(); });
}

void PageHandler::fireLayerListChanged() {
    this->listeners.tell([&](PageListener& pl) { pl.layerListChanged(); });
}

void PageHandler::fireLayerInUseChanged() {
    this->listeners.tell([&](PageListener& pl) { pl.layerInUseChanged(); });
}

void PageHandler::fireLayersLookChanged() {
    this->listeners.tell([&](PageListener& pl) { pl.layersLookChanged(); });
}
