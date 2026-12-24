#include "PdfWords.h"

#include <algorithm>  // for min, max
#include <cmath>      // for abs

#include "control/interaction/ElementInteraction.h"  // for interactionFor

#include "XojPdfPage.h"  // for XojPdfPage, XojPdfRectangle

std::optional<xoj::util::Rectangle<double>> xoj::pdf::wordsAbove(const Element& e, XojPdfPage& page) {
    const auto line = xoj::interaction::interactionFor(e).underline(e);
    if (!line) {
        return std::nullopt;
    }
    // Higher letters are cut off at the top
    constexpr double MAX_HEIGHT = 150;
    constexpr double TOLERANCE = 0.5;
    const auto found = page.selectTextLines({line->left, line->y - MAX_HEIGHT, line->right, line->y + TOLERANCE},
                                            XojPdfPageSelectionStyle::Area);
    double top = line->y;
    for (const auto& r: found.rects) {
        if (std::abs(std::max(r.y1, r.y2) - line->y) <= TOLERANCE) {  // not a line of text further up
            top = std::min({top, r.y1, r.y2});
        }
    }
    if (top == line->y) {
        return std::nullopt;
    }
    return xoj::util::Rectangle<double>(line->left, top, line->right - line->left, line->y - top);
}
