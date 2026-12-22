/*
 * Xournal++
 *
 * Vertical centering of the pages in the canvas, with a bar shown above it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for max

namespace xoj::layout {

/// Padding added above and below the pages (px)
struct VerticalCentering {
    int top = 0;
    int bottom = 0;
};

/**
 * Pages of `contentHeight` px in a canvas of `allocHeight` px under a bar of `topInset` px are centered in the canvas
 * plus the bar, so they keep their screen position when the bar appears. Where that would place them above the canvas,
 * the padding below grows by the difference: the canvas can scroll by it (XournalView scrolls by it when the bar
 * appears). Content that does not fit gets no padding.
 */
inline VerticalCentering verticalCentering(int allocHeight, int contentHeight, int topInset) {
    if (contentHeight >= allocHeight + topInset) {
        return {};
    }
    const int centered = (allocHeight + topInset - contentHeight) / 2 - topInset;
    VerticalCentering c;
    c.top = std::max(0, centered);
    c.bottom = allocHeight + std::max(0, -centered) - contentHeight - c.top;
    return c;
}

}  // namespace xoj::layout
