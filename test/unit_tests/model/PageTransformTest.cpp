/*
 * Xournal++
 *
 * Tests for the geometry of turning and resizing pages
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>

#include <gtest/gtest.h>

#include "model/PageTransform.h"

using xoj::PageChange;
using xoj::PageSize;
using xoj::PageTransform;
using Point = xoj::util::Point<double>;

namespace {
constexpr PageSize PAGE{200, 300};

void expectPoint(Point actual, double x, double y) {
    EXPECT_NEAR(actual.x, x, 1e-9);
    EXPECT_NEAR(actual.y, y, 1e-9);
}
}  // namespace

TEST(PageTransform, TurnsAboutThePage) {
    // The top left corner of the page, and a point near it
    const auto cw = PageTransform::turning(PAGE, 90);
    EXPECT_EQ(cw.size, (PageSize{300, 200}));
    expectPoint(cw.apply(Point{0, 0}), 300, 0);
    expectPoint(cw.apply(Point{2, 3}), 297, 2);
    const auto half = PageTransform::turning(PAGE, 180);
    EXPECT_EQ(half.size, PAGE);
    expectPoint(half.apply(Point{2, 3}), 198, 297);
    const auto ccw = PageTransform::turning(PAGE, -90);
    EXPECT_EQ(ccw.degreesCW, 270);
    expectPoint(ccw.apply(Point{2, 3}), 3, 198);

    for (const auto& t: {cw, half, ccw}) {
        expectPoint(t.invert(t.apply(Point{17, 23})), 17, 23);
        const auto all = t.apply(xoj::util::Rectangle<double>(0, 0, PAGE.width, PAGE.height));
        EXPECT_EQ(all, (xoj::util::Rectangle<double>(0, 0, t.size.width, t.size.height)));
    }
}

TEST(PageTransform, ScalingFitsEvenlyAndCentres) {
    PageChange change;
    change.fit = PageChange::Fit::SCALE;
    change.size = PageSize{400, 400};  // The height decides: 4/3
    const auto t = change.forPage(PAGE);
    EXPECT_NEAR(t.scale, 4.0 / 3.0, 1e-12);
    expectPoint(t.apply(Point{100, 150}), 200, 200);
    expectPoint(t.apply(Point{0, 0}), 200 - 400.0 / 3.0, 0);

    change.size = PageSize{100, 1000};  // The width decides: 1/2
    const auto narrow = change.forPage(PAGE);
    EXPECT_DOUBLE_EQ(narrow.scale, 0.5);
    expectPoint(narrow.apply(Point{0, 0}), 0, 425);
}

TEST(PageTransform, KeepingTheSizeFollowsTheAnchor) {
    PageChange change;
    change.size = PageSize{300, 260};  // 100 wider, 40 lower
    for (const auto& [anchor, x, y]: {std::tuple{Point{0, 0}, 0.0, 0.0},
                                      {Point{0.5, 0.5}, 50.0, -20.0},
                                      {Point{1, 1}, 100.0, -40.0},
                                      {Point{1, 0}, 100.0, 0.0}}) {
        change.anchor = anchor;
        const auto t = change.forPage(PAGE);
        EXPECT_EQ(t.scale, 1.0);
        EXPECT_EQ(t.size, *change.size);
        expectPoint(t.apply(Point{0, 0}), x, y);
    }
}

TEST(PageTransform, TurningComesBeforeSizing) {
    PageChange change;
    change.degreesCW = 90;
    change.size = PageSize{600, 400};  // Twice the turned page
    change.fit = PageChange::Fit::SCALE;
    const auto t = change.forPage(PAGE);
    EXPECT_DOUBLE_EQ(t.scale, 2.0);
    expectPoint(t.apply(Point{2, 3}), 594, 4);
    expectPoint(t.invert(Point{594, 4}), 2, 3);
}

TEST(PageTransform, AFactorGoesByThePagesOwnSize) {
    PageChange change;
    change.factor = 0.5;
    change.fit = PageChange::Fit::SCALE;
    EXPECT_EQ(change.forPage(PAGE).size, (PageSize{100, 150}));
    EXPECT_EQ(change.forPage({1000, 400}).size, (PageSize{500, 200}));
    // Never beyond the limits, and never distorted
    change.factor = 1e-6;
    const auto tiny = change.forPage(PAGE);
    EXPECT_NEAR(tiny.size.width, xoj::MIN_PAGE_LENGTH, 1e-9);
    EXPECT_NEAR(tiny.size.height / tiny.size.width, 1.5, 1e-9);
    change.factor = 1e6;
    EXPECT_NEAR(change.forPage(PAGE).size.height, xoj::MAX_PAGE_LENGTH, 1e-6);
}

TEST(PageTransform, KnowsWhenNothingChanges) {
    PageChange change;
    EXPECT_TRUE(change.forPage(PAGE).isIdentityFor(PAGE));
    change.size = PageSize{200.004, 299.997};  // Only rounded
    EXPECT_TRUE(change.forPage(PAGE).isIdentityFor(PAGE));
    change.size = PageSize{200, 310};
    EXPECT_FALSE(change.forPage(PAGE).isIdentityFor(PAGE));
    EXPECT_TRUE(change.forPage(PAGE).keepsContent());
    // A damaged page must not lead to a division by zero
    change.fit = PageChange::Fit::SCALE;
    EXPECT_TRUE(std::isfinite(change.forPage({0, 0}).scale));
}
