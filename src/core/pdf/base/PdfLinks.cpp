#include "PdfLinks.h"

#include <algorithm>    // for find_if, min, max, clamp
#include <array>        // for array
#include <cmath>        // for abs, ceil
#include <iterator>     // for distance
#include <sstream>      // for ostringstream
#include <string_view>  // for string_view
#include <utility>      // for move, pair

#include "control/interaction/ElementInteraction.h"  // for interactionFor
#include "model/Element.h"                           // for Element
#include "model/Layer.h"                             // for Layer
#include "model/XojPage.h"                           // for XojPage
#include "util/Range.h"                              // for Range
#include "util/Util.h"                               // for npos
#include "util/serdesstream.h"                       // for serdes_stream
#include "view/LinkedWords.h"                        // for LinkedWords

#include "PdfWords.h"  // for wordsAbove

namespace xoj::pdf {

namespace {
class PdfLinkWriter final: public LinkWriter {
public:
    explicit PdfLinkWriter(PdfLink& link): link(link) {}
    void writeUrl(const std::string& url) override { link.uri = toUri(url); }
    void writePage(size_t number) override { link.page = number; }

private:
    PdfLink& link;
};

void appendPercentEncoded(std::string& out, char c) {
    constexpr std::string_view HEX = "0123456789ABCDEF";
    const auto byte = static_cast<unsigned char>(c);
    out += '%';
    out += HEX[byte >> 4U];
    out += HEX[byte & 0xfU];
}

/// Some versions of cairo copy the address into a string of the PDF as it is, where a parenthesis without its partner
/// ends the string too early or never.
std::string withBalancedParentheses(const std::string& uri) {
    int open = 0;
    bool balanced = true;
    for (char c: uri) {
        open += c == '(' ? 1 : (c == ')' ? -1 : 0);
        balanced = balanced && open >= 0;
    }
    if (balanced && open == 0) {
        return uri;
    }
    std::string res;
    for (char c: uri) {
        if (c == '(' || c == ')') {
            appendPercentEncoded(res, c);
        } else {
            res += c;
        }
    }
    return res;
}

/// A text as the value of an attribute of a cairo tag
std::string quoted(const std::string& text) {
    std::string res = "'";
    for (char c: text) {
        if (c == '\'' || c == '\\') {
            res += '\\';
        }
        res += c;
    }
    return res + "'";
}

/// The area of a link in a PDF is an upright rectangle. That around a slanted line would cover its neighbours, so such
/// a line is cut into pieces about as wide as high.
std::vector<xoj::util::Rectangle<double>> areasOf(const xoj::view::LinkedWords& words) {
    constexpr double UPRIGHT = 1e-3;
    constexpr double MAX_PIECES = 200;
    std::vector<xoj::util::Rectangle<double>> areas;
    for (const auto& line: words.lines) {
        const bool upright = std::abs(line.along.x) < UPRIGHT || std::abs(line.along.y) < UPRIGHT;
        const double pieces =
                upright || line.height <= 0 ? 1 : std::clamp(std::ceil(line.width / line.height), 1.0, MAX_PIECES);
        for (int i = 0; i < pieces; ++i) {
            Range range;
            for (const double w: {i * line.width / pieces, (i + 1) * line.width / pieces}) {
                for (const double h: {0.0, line.height}) {
                    range.addPoint(line.origin.x + w * line.along.x + h * line.down.x,
                                   line.origin.y + w * line.along.y + h * line.down.y);
                }
            }
            areas.emplace_back(range.minX, range.minY, range.getWidth(), range.getHeight());
        }
    }
    return areas;
}
}  // namespace

void ExportedPages::add(const XojPage& page, size_t count) {
    this->entries.insert(this->entries.end(), count, Entry{page.getId(), page.getPdfPageNr()});
}

auto ExportedPages::numberOf(PageId page) const -> std::optional<size_t> {
    const auto it =
            std::find_if(this->entries.begin(), this->entries.end(), [&](const Entry& e) { return e.page == page; });
    return it == this->entries.end() ? std::nullopt : std::optional<size_t>(std::distance(this->entries.begin(), it));
}

auto ExportedPages::pageAt(size_t number) const -> std::optional<PageId> {
    return number < this->entries.size() ? std::optional<PageId>(this->entries[number].page) : std::nullopt;
}

auto ExportedPages::numberOfPdfPage(size_t pdfPage) const -> std::optional<size_t> {
    if (pdfPage == npos) {
        return std::nullopt;
    }
    const auto it = std::find_if(this->entries.begin(), this->entries.end(),
                                 [&](const Entry& e) { return e.pdfPage == pdfPage; });
    return it == this->entries.end() ? std::nullopt : std::optional<size_t>(std::distance(this->entries.begin(), it));
}

std::vector<const Layer*> visibleLayersOf(const XojPage& page) {
    std::vector<const Layer*> layers;
    for (const Layer* layer: page.getLayersView()) {
        if (layer->isVisible()) {
            layers.push_back(layer);
        }
    }
    return layers;
}

std::vector<PdfLink> collectLinks(const std::vector<const Layer*>& layers, const PageNumbers& pages,
                                  XojPdfPage* background) {
    std::vector<PdfLink> links;
    for (const Layer* layer: layers) {
        for (const Element* e: layer->getElementsView()) {
            const auto add = [&](const LinkTarget& target, const std::vector<xoj::util::Rectangle<double>>& areas) {
                PdfLink link{{}, {}, std::nullopt};
                PdfLinkWriter writer(link);
                target.write(writer, pages);
                if (link.page || !link.uri.empty()) {
                    for (const auto& area: areas) {
                        links.push_back({area, link.uri, link.page});
                    }
                }
            };
            if (const auto& target = e->getLink()) {
                auto area = e->getBoundingBox();
                if (const auto words = background ? wordsAbove(*e, *background) : std::nullopt) {
                    area.unite(*words);
                }
                add(*target, {area});
            }
            // On top of the link of the whole element
            for (const auto& words: xoj::interaction::interactionFor(*e).linkedWords(*e)) {
                add(*words.target, areasOf(words));
            }
        }
    }
    return links;
}

void writeLinks(cairo_t* cr, const std::vector<PdfLink>& links) {
    if (cairo_surface_get_type(cairo_get_target(cr)) != CAIRO_SURFACE_TYPE_PDF) {
        return;
    }
    for (const auto& link: links) {
        // Cairo does not apply the transformation to the area of a tag
        const auto& a = link.area;
        std::array<std::pair<double, double>, 4> corners = {
                {{a.x, a.y}, {a.x + a.width, a.y}, {a.x, a.y + a.height}, {a.x + a.width, a.y + a.height}}};
        for (auto& [x, y]: corners) {
            cairo_user_to_device(cr, &x, &y);
        }
        auto [minX, minY] = corners[0];
        auto [maxX, maxY] = corners[0];
        for (const auto& [x, y]: corners) {
            minX = std::min(minX, x);
            minY = std::min(minY, y);
            maxX = std::max(maxX, x);
            maxY = std::max(maxY, y);
        }

        auto attributes = serdes_stream<std::ostringstream>();
        attributes << std::fixed << "rect=[" << minX << " " << minY << " " << maxX - minX << " " << maxY - minY << "] ";
        if (link.page) {
            attributes << "page=" << *link.page + 1;
        } else {
            attributes << uriAttribute(link.uri);
        }
        cairo_tag_begin(cr, CAIRO_TAG_LINK, attributes.str().c_str());
        cairo_tag_end(cr, CAIRO_TAG_LINK);
    }
}

std::string uriAttribute(const std::string& uri) { return "uri=" + quoted(withBalancedParentheses(uri)); }

std::string toUri(const std::string& address) {
    // The characters no URI has. A percent sign stays: the address may be encoded already.
    constexpr std::string_view FORBIDDEN = " <>\"\\^`{|}";
    std::string uri;
    for (char c: address) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte >= 0x7f || FORBIDDEN.find(c) != std::string_view::npos) {
            appendPercentEncoded(uri, c);
        } else {
            uri += c;
        }
    }
    return uri;
}

}  // namespace xoj::pdf
