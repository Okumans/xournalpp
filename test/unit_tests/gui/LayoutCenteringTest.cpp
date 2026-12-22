/*
 * Xournal++
 *
 * Vertical centering of the pages with a bar above the canvas (Layout's top inset)
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "gui/LayoutCentering.h"

using xoj::layout::verticalCentering;

TEST(LayoutCentering, WithoutInsetCentersInTheCanvas) {
    const auto c = verticalCentering(600, 400, 0);
    EXPECT_EQ(c.top, 100);
    EXPECT_EQ(c.bottom, 100);
    const auto odd = verticalCentering(601, 400, 0);
    EXPECT_EQ(odd.top + odd.bottom, 201);  // the total is the canvas: no scrolling
}

TEST(LayoutCentering, InsetKeepsThePagesWhereTheyWereWithoutTheBar) {
    // Without the bar the canvas is 640 px: the pages start 120 px below its top. With a 40 px bar the canvas is 600
    // px and starts 40 px lower: 80 px of padding keep the pages at the same screen position.
    const auto hidden = verticalCentering(640, 400, 0);
    const auto shown = verticalCentering(600, 400, 40);
    EXPECT_EQ(hidden.top, 120);
    EXPECT_EQ(shown.top, 80);
    EXPECT_EQ(40 + shown.top, hidden.top);
    EXPECT_EQ(shown.top + 400 + shown.bottom, 600);
    EXPECT_GE(shown.bottom, 0);
}

TEST(LayoutCentering, InsetTallerThanThePaddingAddsScrollRoomBelow) {
    // Without the bar: 20 px above the pages. With a 40 px bar that would be -20 px: the padding stays 0 and the
    // padding below grows by 20 px, so the view can scroll down by 20 px and keep the pages in place.
    const auto hidden = verticalCentering(640, 600, 0);
    const auto shown = verticalCentering(600, 600, 40);
    EXPECT_EQ(hidden.top, 20);
    EXPECT_EQ(shown.top, 0);
    EXPECT_EQ(shown.top + 600 + shown.bottom, 600 + 20);
}

TEST(LayoutCentering, ContentThatDoesNotFitGetsNoPadding) {
    const auto c = verticalCentering(600, 700, 40);
    EXPECT_EQ(c.top, 0);
    EXPECT_EQ(c.bottom, 0);
    const auto exact = verticalCentering(600, 640, 40);
    EXPECT_EQ(exact.top, 0);
    EXPECT_EQ(exact.bottom, 0);
}

TEST(LayoutCentering, PaddingIsNeverNegative) {
    for (int inset: {0, 10, 40, 100}) {
        for (int content = 0; content <= 800; content += 37) {
            const auto c = verticalCentering(600, content, inset);
            EXPECT_GE(c.top, 0) << inset << " " << content;
            EXPECT_GE(c.bottom, 0) << inset << " " << content;
        }
    }
}
