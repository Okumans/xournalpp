#include "PageLinks.h"

#include <algorithm>     // for any_of, copy_if
#include <cstddef>       // for size_t
#include <iterator>      // for back_inserter
#include <ranges>        // for reverse
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include "model/Document.h"         // for Document
#include "model/Element.h"          // for Element
#include "model/Layer.h"            // for Layer
#include "model/XojPage.h"          // for XojPage
#include "pdf/base/PdfWords.h"      // for wordsAbove
#include "pdf/base/XojPdfAction.h"  // for XojPdfAction
#include "pdf/base/XojPdfPage.h"    // for XojPdfPage, XojPdfPageSPtr
#include "util/Rectangle.h"         // for Rectangle
#include "util/Util.h"              // for npos

#include "ElementInteraction.h"  // for interactionFor, HitContext
#include "PickAt.h"              // for pickAt, PickLayer

namespace xoj::interaction {

namespace {
/// The elements with a link, in all visible layers. An element without one does not hide a link below it: what is
/// drawn over a link of the PDF has never hidden it either.
class ElementLinks final: public LinkSource {
public:
    /// @param purpose Pick for links right under the pointer, Activate for those close to it and for the inside of
    /// hollow shapes
    explicit ElementLinks(HitPurpose purpose): purpose(purpose) {}

    std::optional<FoundLink> at(const Document&, XojPage& page, double x, double y, double zoom) override {
        if (!hasLinks) {
            hasLinks = hasLinkedElements(page);
        }
        if (!*hasLinks) {
            return std::nullopt;
        }

        std::vector<PickLayer> linked;
        const auto layers = page.getLayersView();
        for (size_t id = layers.size(); id > 0; --id) {
            if (!layers[id - 1]->isVisible()) {
                continue;
            }
            PickLayer pick;
            pick.layerId = id;
            for (const Element* e: layers[id - 1]->getElementsView()) {
                if (e->hasLinks()) {
                    pick.elements.push_back(e);
                }
            }
            linked.push_back(std::move(pick));
        }
        return linkAmong(linked, x, y, zoom, purpose, words);
    }

    void elementsChanged() override {
        hasLinks.reset();
        words.clear();
    }
    void pageChanged() override { elementsChanged(); }

private:
    HitPurpose purpose;
    std::optional<bool> hasLinks;
    LinkedWordsCache words;
};

/// The words of the PDF that a linked line is drawn under. The line alone would be hard to hit.
class UnderlinedPdfWords final: public LinkSource {
public:
    std::optional<FoundLink> at(const Document& doc, XojPage& page, double x, double y, double) override {
        if (!areas) {
            areas.emplace();
            const size_t pdfPageNr = page.getPdfPageNr();
            XojPdfPageSPtr pdfPage;  // Asked for only if needed: it may have to wait for a render
            for (const Layer* layer: page.getLayersView()) {
                if (pdfPageNr == npos || !layer->isVisible()) {
                    continue;
                }
                for (const Element* e: layer->getElementsView()) {
                    if (e->getLink() && !pdfPage && !(pdfPage = doc.getPdfPage(pdfPageNr))) {
                        return std::nullopt;
                    }
                    if (const auto words = e->getLink() ? xoj::pdf::wordsAbove(*e, *pdfPage) : std::nullopt) {
                        areas->push_back({xoj::view::UnderlineLook::line(*words), e->getLink()});
                    }
                }
            }
        }
        // The one drawn last is on top
        for (const auto& [line, target]: *areas | std::views::reverse) {
            if (line.contains({x, y})) {
                return FoundLink{target, std::make_shared<xoj::view::UnderlineLook>(std::vector{line})};
            }
        }
        return std::nullopt;
    }

    void elementsChanged() override { areas.reset(); }
    void pageChanged() override { areas.reset(); }

private:
    struct Area {
        xoj::view::UnderlineLook::Line line;
        LinkTargetPtr target;
    };
    std::optional<std::vector<Area>> areas;
};

/// The links of the PDF page in the background
class PdfLinks final: public LinkSource {
public:
    std::optional<FoundLink> at(const Document& doc, XojPage& page, double x, double y, double) override {
        const size_t pdfPageNr = page.getPdfPageNr();
        if (pdfPageNr == npos) {
            return std::nullopt;
        }
        if (!areas || pageOfAreas != pdfPageNr) {
            areas.emplace();
            pageOfAreas = pdfPageNr;
            if (const XojPdfPageSPtr pdfPage = doc.getPdfPage(pdfPageNr)) {
                for (auto&& [rect, action]: pdfPage->getLinks()) {
                    if (auto target = linkFromPdf(action->getDestination())) {
                        areas->push_back({rect.x1, rect.y1, rect.x2, rect.y2, std::move(target)});
                    }
                }
            }
        }
        for (const auto& a: *areas) {
            if (a.x1 <= x && x <= a.x2 && a.y1 <= y && y <= a.y2) {
                const xoj::util::Rectangle<double> rect(a.x1, a.y1, a.x2 - a.x1, a.y2 - a.y1);
                return FoundLink{a.target, std::make_shared<xoj::view::UnderlineLook>(
                                                   std::vector{xoj::view::UnderlineLook::line(rect)})};
            }
        }
        return std::nullopt;
    }

    void elementsChanged() override {}
    void pageChanged() override { areas.reset(); }

private:
    struct Area {
        double x1, y1, x2, y2;  ///< page coordinates
        LinkTargetPtr target;
    };
    std::optional<std::vector<Area>> areas;
    size_t pageOfAreas = npos;
};
}  // namespace

PageLinks::PageLinks() {
    // What is drawn on the page comes before the PDF below it, except for links that are only near the pointer
    this->sources.push_back(std::make_unique<ElementLinks>(HitPurpose::Pick));
    this->sources.push_back(std::make_unique<UnderlinedPdfWords>());
    this->sources.push_back(std::make_unique<PdfLinks>());
    this->sources.push_back(std::make_unique<ElementLinks>(HitPurpose::Activate));
}

PageLinks::~PageLinks() = default;

std::optional<FoundLink> PageLinks::at(Document& doc, const PageRef& page, double x, double y, double zoom) {
    std::shared_lock lock(doc);
    for (const auto& source: this->sources) {
        if (auto link = source->at(doc, *page, x, y, zoom)) {
            return link;
        }
    }
    return std::nullopt;
}

void PageLinks::elementsChanged() {
    for (const auto& source: this->sources) {
        source->elementsChanged();
    }
}

void PageLinks::pageChanged() {
    for (const auto& source: this->sources) {
        source->pageChanged();
    }
}

bool hasLinkedElements(const XojPage& page) {
    const auto layers = page.getLayersView();
    return std::any_of(layers.begin(), layers.end(), [](const Layer* l) {
        const auto elements = l->getElementsView();
        return std::any_of(elements.begin(), elements.end(), [](const Element* e) { return e->hasLinks(); });
    });
}

std::vector<std::unique_ptr<xoj::view::LinkLook>> linkLooksOf(const Element& e, bool withText) {
    const auto& interaction = interactionFor(e);
    std::vector<std::unique_ptr<xoj::view::LinkLook>> looks;
    if (e.getLink()) {
        if (auto look = interaction.linkLook(e)) {
            looks.push_back(std::move(look));
        }
    }
    std::vector<xoj::view::UnderlineLook::Line> lines;
    if (withText) {
        for (const auto& words: interaction.linkedWords(e)) {
            lines.insert(lines.end(), words.lines.begin(), words.lines.end());
        }
    }
    if (!lines.empty()) {
        looks.push_back(std::make_unique<xoj::view::UnderlineLook>(std::move(lines)));
    }
    return looks;
}

const std::vector<xoj::view::LinkedWords>& LinkedWordsCache::of(const Element& e) {
    const auto [it, isNew] = words.try_emplace(&e);
    if (isNew) {
        it->second = interactionFor(e).linkedWords(e);
    }
    return it->second;
}

std::optional<FoundLink> linkAmong(std::span<const PickLayer> layers, double x, double y, double zoom,
                                   HitPurpose purpose, LinkedWordsCache& cache) {
    std::vector<PickLayer> whole;
    whole.reserve(layers.size());
    for (const auto& layer: layers) {
        auto& linked = whole.emplace_back();
        std::copy_if(layer.elements.begin(), layer.elements.end(), std::back_inserter(linked.elements),
                     [](const Element* e) { return e->getLink() != nullptr; });
    }
    const auto picked = pickAt(whole, x, y, HitContext{zoom, purpose}, {.interior = purpose == HitPurpose::Activate});

    const auto pickedLink = [&]() {
        const Element& e = *picked.element;
        return FoundLink{e.getLink(), interactionFor(e).linkLook(e), true};
    };

    // Front to back, down to an element that is right under the pointer
    const bool hides = picked && picked.hit.distance == 0.0;
    for (const auto& layer: layers) {
        for (const Element* e: layer.elements | std::views::reverse) {
            if (e->hasBoundingBoxContaining(x, y)) {
                for (const auto& words: cache.of(*e)) {
                    if (words.contains({x, y})) {
                        return FoundLink{words.target, std::make_shared<xoj::view::UnderlineLook>(words.lines), true};
                    }
                }
            }
            if (hides && e == picked.element) {
                return pickedLink();
            }
        }
    }
    return picked ? std::optional(pickedLink()) : std::nullopt;
}

}  // namespace xoj::interaction
