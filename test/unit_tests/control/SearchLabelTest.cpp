#include <cmath>    // for abs, cos, sin
#include <cstddef>  // for size_t
#include <memory>   // for make_unique, make_shared
#include <string>   // for string
#include <utility>  // for move

#include <gtest/gtest.h>

#include "control/SearchControl.h"
#include "model/Font.h"
#include "model/Layer.h"
#include "model/PageRef.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfPage.h"
#include "util/Color.h"

#include "DocumentEdit.h"

namespace {
std::unique_ptr<Text> makeLabel(const std::string& text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 12));
    t->setAlignment(TextAlignment::CENTER);
    t->setColor(Color(0x000000U));
    t->setText(text);
    return t;
}

std::unique_ptr<Shape> closed(double cx, double cy, double angle, const std::string& label) {
    auto s = Shape::makeClosed(ShapeKind::Rectangle, {{cx, cy}, 200, 80, angle}, Color(0x000000U), ShapeStyle{});
    if (!label.empty()) {
        s->setLabel(makeLabel(label));
    }
    return s;
}

struct Result {
    size_t occurrences = 0;
    bool found = false;
    XojPdfRectangle rect;
};

Result search(const PageRef& page, const std::string& needle, size_t index = 1) {
    SearchControl control(page, nullptr);
    Result r;
    r.found = control.search(needle, index, &r.occurrences, &r.rect);
    return r;
}
}  // namespace

TEST(SearchLabel, FindsWordsInLabels) {
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto* layer = page->getSelectedLayer();
    layer->addElement(xoj::test::writeTo(*layer), closed(100, 100, 0, "alpha beta"));
    layer->addElement(xoj::test::writeTo(*layer), closed(100, 300, 0, "gamma"));
    layer->addElement(xoj::test::writeTo(*layer), closed(100, 500, 0, ""));
    layer->addElement(xoj::test::writeTo(*layer),
                      Shape::makeLinear(ShapeKind::Line, {{10, 700}, {300, 700}}, Color(0x000000U), ShapeStyle{}));

    const auto beta = search(page, "beta");
    EXPECT_EQ(beta.occurrences, 1U);
    EXPECT_TRUE(beta.found);
    // The match is on the page, inside the first shape
    EXPECT_GT(beta.rect.x1, 0);
    EXPECT_LT(beta.rect.x2, 200);
    EXPECT_GT(beta.rect.y1, 60);
    EXPECT_LT(beta.rect.y2, 140);
    EXPECT_LT(beta.rect.x1, beta.rect.x2);
    EXPECT_LT(beta.rect.y1, beta.rect.y2);

    EXPECT_EQ(search(page, "GAMMA").occurrences, 1U);  // case-insensitive, like text boxes
    EXPECT_EQ(search(page, "a").occurrences, 5U);      // alph(2) bet(1) gamm(2)
    EXPECT_EQ(search(page, "nothing").occurrences, 0U);
}

TEST(SearchLabel, LabelsOfLinearShapesAreFound) {
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    auto line = Shape::makeLinear(ShapeKind::Arrow, {{10, 700}, {300, 700}}, Color(0x000000U), ShapeStyle{});
    line->setLabel(makeLabel("goes to"));
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()), std::move(line));
    const auto r = search(page, "goes");
    EXPECT_EQ(r.occurrences, 1U);
    EXPECT_GT(r.rect.x1, 10);
    EXPECT_LT(r.rect.x2, 300);
    EXPECT_GT(r.rect.y1, 650);
    EXPECT_LT(r.rect.y2, 750);
}

TEST(SearchLabel, MatchInARotatedLabelIsItsAxisAlignedBox) {
    auto upright = std::make_shared<XojPage>(595.0, 842.0);
    upright->getSelectedLayer()->addElement(xoj::test::writeTo(*upright->getSelectedLayer()),
                                            closed(300, 300, 0, "alpha beta"));
    auto rotated = std::make_shared<XojPage>(595.0, 842.0);
    constexpr double angle = 0.5;
    rotated->getSelectedLayer()->addElement(xoj::test::writeTo(*rotated->getSelectedLayer()),
                                            closed(300, 300, angle, "alpha beta"));

    const auto u = search(upright, "beta");
    const auto r = search(rotated, "beta");
    ASSERT_EQ(u.occurrences, 1U);
    ASSERT_EQ(r.occurrences, 1U);

    // The word's box is rotated about the centre of the shape, and the match is the box around the result
    const double w = u.rect.x2 - u.rect.x1, h = u.rect.y2 - u.rect.y1;
    const double cx = (u.rect.x1 + u.rect.x2) / 2 - 300, cy = (u.rect.y1 + u.rect.y2) / 2 - 300;
    const double c = std::cos(angle), s = std::sin(angle);
    const double rcx = 300 + c * cx - s * cy, rcy = 300 + s * cx + c * cy;
    const double rw = std::abs(c) * w + std::abs(s) * h, rh = std::abs(s) * w + std::abs(c) * h;
    EXPECT_NEAR(r.rect.x1, rcx - rw / 2, 1e-6);
    EXPECT_NEAR(r.rect.x2, rcx + rw / 2, 1e-6);
    EXPECT_NEAR(r.rect.y1, rcy - rh / 2, 1e-6);
    EXPECT_NEAR(r.rect.y2, rcy + rh / 2, 1e-6);
}

TEST(SearchLabel, HiddenLayersAreNotSearched) {
    auto page = std::make_shared<XojPage>(595.0, 842.0);
    page->getSelectedLayer()->addElement(xoj::test::writeTo(*page->getSelectedLayer()),
                                         closed(100, 100, 0, "alpha beta"));
    page->getSelectedLayer()->setVisible(xoj::test::writeTo(*page->getSelectedLayer()), false);
    EXPECT_EQ(search(page, "beta").occurrences, 0U);
}
