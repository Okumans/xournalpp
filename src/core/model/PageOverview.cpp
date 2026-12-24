#include "PageOverview.h"

#include "model/Document.h"  // for Document
#include "model/Element.h"   // for Element
#include "model/Layer.h"     // for Layer
#include "model/XojPage.h"   // for XojPage

using xoj::util::Rectangle;

namespace xoj {

namespace {
/// Nobody sees whether a stroke is cut by less
constexpr double TOLERANCE = 1.0;

bool isWithin(const Rectangle<double>& r, PageSize page) {
    return r.x >= -TOLERANCE && r.y >= -TOLERANCE && r.x + r.width <= page.width + TOLERANCE &&
           r.y + r.height <= page.height + TOLERANCE;
}
}  // namespace

PageOverview PageOverview::of(const XojPage& page) {
    PageOverview res;
    res.size = {page.getWidth(), page.getHeight()};
    const auto type = page.getBackgroundType();
    res.background = type.isPdfPage() ? Background::PDF : type.isImagePage() ? Background::IMAGE : Background::PATTERN;
    const Rectangle<double> sheet{0, 0, res.size.width, res.size.height};
    for (const Layer* layer: page.getLayersView()) {
        for (const Element* element: layer->getElementsView()) {
            res.annotated = true;
            if (const auto visible = element->getBoundingBox().intersects(sheet)) {
                if (res.annotations) {
                    res.annotations->unite(*visible);
                } else {
                    res.annotations = visible;
                }
            }
        }
    }
    return res;
}

std::vector<PageOverview> PageOverview::of(const Document& doc) {
    std::vector<PageOverview> res;
    res.reserve(doc.getPageCount());
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        res.push_back(of(*doc.getPage(i)));
    }
    return res;
}

bool PageOverview::losesAnnotations(const PageChange& change) const {
    if (!this->annotations) {
        return false;
    }
    const auto t = change.forPage(this->size);
    return !isWithin(change.annotations ? t.apply(*this->annotations) : *this->annotations, t.size);
}

bool PageOverview::cutsBackground(const PageChange& change) const {
    if (this->background == Background::PATTERN) {
        return false;
    }
    const auto t = change.forPage(this->size);
    return !isWithin(t.apply(Rectangle<double>{0, 0, this->size.width, this->size.height}), t.size);
}

}  // namespace xoj
