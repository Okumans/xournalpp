#include "XojPage.h"

#include <algorithm>  // for find, transform
#include <iterator>   // for back_insert_iterator, back_inserter, begin
#include <utility>    // for move

#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/Element.h"  // for Element
#include "model/Layer.h"     // for Layer, Layer::Index
#include "model/PageType.h"  // for PageType
#include "util/Assert.h"     // for xoj_assert
#include "util/i18n.h"       // for _

#include "PageBackground.h"  // for PageBackground

XojPage::XojPage(double width, double height, bool suppressLayerCreation, PageId id):
        id(id), width(width), height(height) {
    if (!suppressLayerCreation) {
        // ensure at least one valid layer exists
        putOn(new Layer(), 0);
        this->currentLayer = 1;
    }
}

XojPage::XojPage(double width, double height, PageBackground background): XojPage(width, height) {
    this->background = std::move(background);
}

XojPage::~XojPage() {
    for (Layer* l: this->layer) {
        delete l;
    }
    this->layer.clear();
}

XojPage::XojPage(XojPage const& page): XojPage(page, &Layer::clone) {}

XojPage::XojPage(XojPage const& page, Layer* (Layer::*copyLayer)() const):
        background(page.background),
        width(page.width),
        height(page.height),
        currentLayer(page.currentLayer),
        backgroundVisible(page.backgroundVisible),
        backgroundName(page.backgroundName),
        extras(page.extras),
        backgroundExtras(page.backgroundExtras) {
    this->layer.reserve(page.layer.size());
    std::transform(begin(page.layer), end(page.layer), std::back_inserter(this->layer),
                   [copyLayer](const Layer* layer) { return (layer->*copyLayer)(); });
    for (Layer* l: this->layer) {
        l->setPage(this);
    }
}

void XojPage::check(const DocumentWrite& write) const { xoj_assert(write.covers(this->document)); }

void XojPage::putOn(Layer* layer, Layer::Index index) {
    this->layer.insert(std::next(this->layer.begin(), static_cast<ptrdiff_t>(index)), layer);
    layer->setPage(this);
}

void XojPage::setBackground(const DocumentWrite& write, PageBackground value) {
    check(write);
    this->background = std::move(value);
}

void XojPage::setExtras(const DocumentWrite& write, xoj::Extras value) {
    check(write);
    this->extras = std::move(value);
}

void XojPage::setBackgroundExtras(const DocumentWrite& write, xoj::Extras value) {
    check(write);
    this->backgroundExtras = std::move(value);
}

auto XojPage::getId() const -> PageId { return this->id; }

auto XojPage::clone() -> XojPage* { return new XojPage(*this); }

auto XojPage::copyForOutput() const -> std::shared_ptr<XojPage> {
    std::shared_ptr<XojPage> copy(new XojPage(*this, &Layer::copyForOutput));
    copy->id = this->id;
    return copy;
}

void XojPage::addLayer(const DocumentWrite& write, Layer* layer) {
    check(write);

    putOn(layer, this->layer.size());
    this->currentLayer = npos;
}

void XojPage::insertLayer(const DocumentWrite& write, Layer* layer, Layer::Index index) {
    check(write);

    if (index >= this->layer.size()) {
        addLayer(write, layer);
        return;
    }

    putOn(layer, index);
    this->currentLayer = index + 1;
}

Layer* XojPage::removeLayer(const DocumentWrite& write, Layer* l) {
    check(write);

    if (auto it = std::find(layer.begin(), layer.end(), l); it != layer.end()) {
        l->dismissWatchers();
        l->setPage(nullptr);
        this->layer.erase(it);
    }
    this->currentLayer = npos;
    // ensure at least one valid layer exists
    if (layer.empty()) {
        auto* replacement = new Layer();
        addLayer(write, replacement);
        return replacement;
    }
    return nullptr;
}

void XojPage::setSelectedLayerId(const DocumentWrite& write, Layer::Index id) {
    check(write);
    xoj_assert(id <= this->layer.size());
    // Without assertions, a number which does not exist must not be stored either: getSelectedLayer() would read past
    // the end
    this->currentLayer = std::min<Layer::Index>(id, this->layer.size());
}

auto XojPage::getLayers() const -> const std::vector<Layer*>& { return this->layer; }

auto XojPage::getLayersView() const -> xoj::util::PointerContainerView<std::vector<Layer*>> { return this->layer; }

auto XojPage::getLayerCount() const -> Layer::Index { return this->layer.size(); }

/**
 * Layer ID 0 = Background, Layer ID 1 = Layer 1
 */
auto XojPage::getSelectedLayerId() const -> Layer::Index {
    return this->currentLayer == npos ? this->layer.size() : this->currentLayer;
}

void XojPage::setLayerVisible(const DocumentWrite& write, Layer::Index layerId, bool visible) {
    check(write);

    if (layerId == 0) {
        backgroundVisible = visible;
        return;
    }

    layerId--;
    if (layerId >= this->layer.size()) {
        return;
    }

    this->layer[layerId]->setVisible(write, visible);
}

auto XojPage::isLayerVisible(Layer::Index layerId) const -> bool {
    if (layerId == 0) {
        return backgroundVisible;
    }

    layerId--;
    if (layerId >= this->layer.size()) {
        return false;
    }

    return this->layer[layerId]->isVisible();
}

void XojPage::setBackgroundPdfPageNr(const DocumentWrite& write, size_t page) {
    check(write);

    this->background.pdfPage = page;
    this->background.type = PageType(PageType::PDF);
}

void XojPage::setBackgroundColor(const DocumentWrite& write, Color color) {
    check(write);
    this->background.color = color;
}

auto XojPage::getBackgroundColor() const -> Color { return this->background.color; }

void XojPage::setSize(const DocumentWrite& write, double width, double height) {
    check(write);

    this->width = width;
    this->height = height;
}

auto XojPage::getWidth() const -> double { return this->width; }

auto XojPage::getHeight() const -> double { return this->height; }

auto XojPage::getPdfPageNr() const -> size_t { return this->background.pdfPage; }

auto XojPage::isAnnotated() const -> bool {
    for (Layer* l: this->layer) {
        if (l->isAnnotated()) {
            return true;
        }
    }
    return false;
}

void XojPage::setBackgroundType(const DocumentWrite& write, const PageType& bgType) {
    check(write);

    this->background.type = bgType;

    if (!bgType.isPdfPage()) {
        this->background.pdfPage = npos;
    }
    if (!bgType.isImagePage()) {
        this->background.image.free();
    }
}

auto XojPage::getBackgroundType() const -> const PageType& { return this->background.type; }

auto XojPage::getBackgroundImage() const -> const BackgroundImage& { return this->background.image; }

void XojPage::setBackgroundImage(const DocumentWrite& write, BackgroundImage img) {
    check(write);
    this->background.image = std::move(img);
}

auto XojPage::getSelectedLayer() const -> Layer* {
    xoj_assert(!layer.empty());
    size_t layer = getSelectedLayerId();

    if (layer > 0) {
        layer--;
    }

    return this->layer[layer];
}

auto XojPage::findElement(ElementId id) const -> FoundElement {
    for (Layer* l: this->layer) {
        for (const auto& e: l->getElements()) {
            if (e->getElementId() == id) {
                return {l, e.get()};
            }
        }
    }
    return {};
}

auto XojPage::getBackgroundName() const -> std::string { return backgroundName.value_or(_("Background")); }

auto XojPage::backgroundHasName() const -> bool { return backgroundName.has_value(); }

void XojPage::setBackgroundName(const DocumentWrite& write, const std::string& newName) {
    check(write);
    backgroundName = newName;
}

void XojPage::resetBackgroundName(const DocumentWrite& write) {
    check(write);
    backgroundName.reset();
}

auto XojPage::getHighlighterOperator() const -> cairo_operator_t {
    const auto& bgType = this->getBackgroundType();

    // PDF and Image backgrounds default to light-canvas blending
    return bgType.isSpecial() ? CAIRO_OPERATOR_MULTIPLY : this->getBackgroundColor().getHighlighterOperator();
}
