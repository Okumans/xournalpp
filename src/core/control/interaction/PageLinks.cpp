#include "PageLinks.h"

#include <algorithm>     // for any_of
#include <cstddef>       // for size_t
#include <shared_mutex>  // for shared_lock
#include <utility>       // for move

#include "control/ToolEnums.h"      // for TOOL_NONE
#include "model/Document.h"         // for Document
#include "model/Element.h"          // for Element
#include "model/Layer.h"            // for Layer
#include "model/XojPage.h"          // for XojPage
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
                if (e->getLink()) {
                    pick.elements.push_back(e);
                }
            }
            linked.push_back(std::move(pick));
        }
        const auto picked = pickAt(linked, x, y, HitContext{zoom, TOOL_NONE, purpose},
                                   {.interior = purpose == HitPurpose::Activate});
        if (!picked) {
            return std::nullopt;
        }
        return FoundLink{picked.element->getLink(), linkLookOf(*picked.element), true};
    }

    void elementsChanged() override { hasLinks.reset(); }
    void pageChanged() override { hasLinks.reset(); }

private:
    HitPurpose purpose;
    std::optional<bool> hasLinks;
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
        return std::any_of(elements.begin(), elements.end(), [](const Element* e) { return e->getLink() != nullptr; });
    });
}

std::unique_ptr<xoj::view::LinkLook> linkLookOf(const Element& e) { return interactionFor(e).linkLook(e); }

}  // namespace xoj::interaction
