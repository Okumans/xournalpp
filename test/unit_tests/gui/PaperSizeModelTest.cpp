/*
 * Xournal++
 *
 * Tests for PaperSizeModel: ratio, lock, orientation, scale and turns
 *
 * @license GNU GPLv2 or later
 */

#include <gtest/gtest.h>

#include "gui/PaperSizeModel.h"

using xoj::PageSize;

namespace {
constexpr PageSize SLIDE{720, 540};  // 4:3
constexpr PageSize A4{595.28, 841.89};

void expectSize(const PaperSizeModel& m, double width, double height) {
    EXPECT_NEAR(m.getSize().width, width, 1e-6);
    EXPECT_NEAR(m.getSize().height, height, 1e-6);
}
}  // namespace

TEST(PaperSizeModel, WidthAndHeightAreFreeAtFirst) {
    PaperSizeModel m(SLIDE);
    EXPECT_FALSE(m.isRatioLocked());
    m.setWidth(600);
    expectSize(m, 600, 540);
    m.setHeight(700);
    expectSize(m, 600, 700);
    EXPECT_EQ(m.isLandscape(), false);
    EXPECT_FALSE(m.getFactor());
}

TEST(PaperSizeModel, TheLockKeepsTheRatio) {
    PaperSizeModel m(SLIDE);
    m.setRatioLocked(true);
    EXPECT_EQ(m.getRatio(), PaperRatio::ORIGINAL);
    expectSize(m, 720, 540);
    m.setWidth(360);
    expectSize(m, 360, 270);
    m.setHeight(540);
    expectSize(m, 720, 540);

    m.setRatioLocked(false);
    m.setWidth(1000);
    m.setRatioLocked(true);
    EXPECT_EQ(m.getRatio(), PaperRatio::CURRENT);
    m.setWidth(500);
    expectSize(m, 500, 270);
}

TEST(PaperSizeModel, RatiosWorkInBothOrientations) {
    PaperSizeModel m(A4);
    m.setRatio(PaperRatio::R16_9);
    expectSize(m, 595.28, 595.28 * 16 / 9);
    m.setLandscape(true);
    expectSize(m, 595.28 * 16 / 9, 595.28);
    m.setHeight(900);
    expectSize(m, 1600, 900);
    // A square has no orientation, but the one before counts for what comes next
    m.setRatio(PaperRatio::SQUARE);
    expectSize(m, 1600, 1600);
    EXPECT_FALSE(m.isLandscape());
    m.setRatio(PaperRatio::R4_3);
    expectSize(m, 1600, 1200);
    m.setRatio(PaperRatio::ORIGINAL);
    expectSize(m, 1600, 1600 * 595.28 / 841.89);
}

TEST(PaperSizeModel, APaperSizeBringsItsRatio) {
    PaperSizeModel m(SLIDE);
    m.setPaper(A4);
    expectSize(m, A4.width, A4.height);
    EXPECT_EQ(m.getRatio(), PaperRatio::A_SERIES);
    m.setPaper({148 * 72 / 25.4, 210 * 72 / 25.4});
    EXPECT_EQ(m.getRatio(), PaperRatio::A_SERIES);
    m.setPaper({612, 792});
    EXPECT_EQ(m.getRatio(), PaperRatio::LETTER);
    m.setWidth(306);
    expectSize(m, 306, 396);
    m.setPaper({612, 1008});  // Legal
    EXPECT_EQ(m.getRatio(), PaperRatio::CURRENT);
    m.setPaper({320, 180});
    EXPECT_EQ(m.getRatio(), PaperRatio::R16_9);
}

TEST(PaperSizeModel, TheScaleGoesWithTheSize) {
    PaperSizeModel m(SLIDE);
    EXPECT_DOUBLE_EQ(m.getScale(), 1.0);
    m.setScale(1.5);
    expectSize(m, 1080, 810);
    ASSERT_TRUE(m.getFactor());
    EXPECT_DOUBLE_EQ(*m.getFactor(), 1.5);
    m.setWidth(360);
    EXPECT_DOUBLE_EQ(m.getScale(), 0.5);  // What fits in
    EXPECT_FALSE(m.getFactor());
    m.setPaper(A4);
    m.setScale(1.0);  // Back to the ratio of the page
    expectSize(m, 720, 540);
    EXPECT_EQ(m.getRatio(), PaperRatio::ORIGINAL);
}

TEST(PaperSizeModel, TurningSwapsTheSidesAndTheRatio) {
    PaperSizeModel m(SLIDE);
    m.setRatioLocked(true);
    m.turn(90);
    expectSize(m, 540, 720);
    EXPECT_EQ(m.getDegrees(), 90);
    ASSERT_TRUE(m.getFactor()) << "each page keeps its size";
    EXPECT_DOUBLE_EQ(m.getScale(), 1.0);
    m.setWidth(270);
    expectSize(m, 270, 360);
    m.turn(-90);
    expectSize(m, 360, 270);
    EXPECT_EQ(m.getDegrees(), 0);
    m.turn(180);
    expectSize(m, 360, 270);
    EXPECT_EQ(m.getDegrees(), 180);

    // The orientation is only about the paper
    m.setLandscape(false);
    expectSize(m, 270, 360);
    EXPECT_EQ(m.getDegrees(), 180);

    m.reset();
    expectSize(m, 720, 540);
    EXPECT_EQ(m.getDegrees(), 0);
    EXPECT_TRUE(m.getFactor());
    EXPECT_FALSE(m.isRatioLocked());
}

TEST(PaperSizeModel, StaysWithinTheLimits) {
    PaperSizeModel m(SLIDE);
    m.setWidth(0);
    expectSize(m, xoj::MIN_PAGE_LENGTH, 540);
    m.setHeight(1e9);
    expectSize(m, xoj::MIN_PAGE_LENGTH, xoj::MAX_PAGE_LENGTH);
    m.reset();
    m.setRatioLocked(true);
    m.setHeight(xoj::MAX_PAGE_LENGTH);  // The width would be too large
    expectSize(m, xoj::MAX_PAGE_LENGTH, xoj::MAX_PAGE_LENGTH * 0.75);
    m.setScale(0);
    expectSize(m, xoj::MIN_PAGE_LENGTH / 0.75, xoj::MIN_PAGE_LENGTH);
    EXPECT_GT(*m.getFactor(), 0.0);

    // A page that is larger already may stay so
    PaperSizeModel huge({20000, 300});
    huge.setHeight(400);
    expectSize(huge, 20000, 400);
    // A damaged one does not lead to a division by zero
    PaperSizeModel damaged({0, 0});
    damaged.setScale(2);
    damaged.setRatio(PaperRatio::ORIGINAL);
    EXPECT_GT(damaged.getSize().width, 0);
}
