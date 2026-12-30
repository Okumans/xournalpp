/*
 * Xournal++
 *
 * Which part of a page is rendered, and how finely
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for max, min
#include <cmath>      // for sqrt

#include "util/Range.h"  // for Range

namespace xoj::view {

/// A page of at most so many pixels is rendered as a whole
constexpr double WHOLE_PAGE_PIXELS = 8e6;
/// The size of the overview: the whole page, more coarsely, seen where a page rendered in part is not rendered yet
constexpr double OVERVIEW_PIXELS = 2e6;
/// How far a part reaches beyond the visible area. In pixels of the layout, as are the next two
constexpr double PART_MARGIN = 512;
/// A new part is rendered when less than this is left between the visible area and the end of the present one
constexpr double PART_RESERVE = 192;
/// How far beyond the visible area the canvas has textures made
constexpr double TEXTURE_MARGIN = 128;

/// What a render job makes of a page
struct RenderTarget {
    double zoom = 1.0;
    int dpiScale = 1;
    /// The area of the page, in its own coordinates
    Range page;
    /// Of it; empty if nothing of the page is near the visible area
    Range part;
    /// The part is the page, and there is no need of an overview
    bool whole = true;
};

/// `area`, in page coordinates, with a margin given in pixels of the layout
inline Range withMargin(Range area, double pixels, double zoom) {
    area.addPadding(pixels / zoom);
    return area;
}

/// Whether nothing of `needed` is outside of `available`, but for the inaccuracy of a computation
inline bool coversArea(const Range& available, const Range& needed) {
    constexpr double EPS = 1e-6;
    return !needed.isValid() ||
           (available.isValid() && available.minX <= needed.minX + EPS && available.minY <= needed.minY + EPS &&
            available.maxX >= needed.maxX - EPS && available.maxY >= needed.maxY - EPS);
}

/**
 * The cost of a page is bounded by the size of the visible area and not by the zoom: the number of pixels is at most
 * WHOLE_PAGE_PIXELS, or twice that of the visible area with its margin.
 *
 * @param page the area of the page, in its own coordinates
 * @param visible the visible area of the canvas, in page coordinates. It may lie outside of the page.
 */
inline RenderTarget planRender(const Range& page, double zoom, int dpiScale, const Range& visible) {
    const double pagePixels = page.getWidth() * page.getHeight() * zoom * zoom * dpiScale * dpiScale;
    if (pagePixels <= WHOLE_PAGE_PIXELS) {
        return {zoom, dpiScale, page, page, true};
    }
    const Range part = withMargin(visible, PART_MARGIN, zoom).intersect(page);
    if (part.isValid() && 2 * part.getWidth() * part.getHeight() >= page.getWidth() * page.getHeight()) {
        return {zoom, dpiScale, page, page, true};
    }
    return {zoom, dpiScale, page, part, false};
}

/// Whether a render of `part` serves the visible area for some time yet
inline bool isPartSufficient(const Range& part, const Range& page, double zoom, const Range& visible) {
    return coversArea(part, withMargin(visible, PART_RESERVE, zoom).intersect(page));
}

/// Pixels per page unit of the overview. It does not depend on the zoom: the overview stays when the zoom changes
inline double overviewZoom(const Range& page) {
    return std::sqrt(OVERVIEW_PIXELS / std::max(1.0, page.getWidth() * page.getHeight()));
}

}  // namespace xoj::view
