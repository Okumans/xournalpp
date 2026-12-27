#include <cairo.h>
#include <gtest/gtest.h>

#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/Color.h"

#include "DocumentEdit.h"

namespace {

TEST(XojPageHighlighterOperatorTest, DefaultPageUsesLightBackgroundOperator) {
    // XojPage defaults bgType to Lined and backgroundColor to Colors::white
    const XojPage page(500.0, 700.0);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, StandardBackgroundColorSelectsOperatorByLuminance) {
    XojPage page(500.0, 700.0);
    page.setBackgroundType(xoj::test::writeTo(page), PageType(PageTypeFormat::Plain));

    page.setBackgroundColor(xoj::test::writeTo(page), Colors::black);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);

    page.setBackgroundColor(xoj::test::writeTo(page), Colors::white);
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, PdfBackgroundForcesMultiplyEvenWithDarkColor) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(xoj::test::writeTo(page), Colors::black);
    page.setBackgroundPdfPageNr(xoj::test::writeTo(page), 0);

    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, ImageBackgroundForcesMultiplyEvenWithDarkColor) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(xoj::test::writeTo(page), Colors::black);
    page.setBackgroundType(xoj::test::writeTo(page), PageType(PageTypeFormat::Image));

    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);
}

TEST(XojPageHighlighterOperatorTest, SwitchingBackgroundTypesUpdatesOperator) {
    XojPage page(500.0, 700.0);
    page.setBackgroundColor(xoj::test::writeTo(page), Colors::black);
    page.setBackgroundType(xoj::test::writeTo(page), PageType(PageTypeFormat::Plain));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);

    page.setBackgroundType(xoj::test::writeTo(page), PageType(PageTypeFormat::Image));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_MULTIPLY);

    page.setBackgroundType(xoj::test::writeTo(page), PageType(PageTypeFormat::Graph));
    EXPECT_EQ(page.getHighlighterOperator(), CAIRO_OPERATOR_SCREEN);
}

}  // namespace
