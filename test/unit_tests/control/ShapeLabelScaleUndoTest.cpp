#include <memory>  // for make_unique

#include <gtest/gtest.h>

#include "model/Font.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/TextAlignment.h"

namespace {
std::unique_ptr<Text> makeLabel(const char* text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 12));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(text);
    return t;
}
}  // namespace

TEST(Shape, ScaleRoundTripExactAfterLabelGrowth) {
    // With unfittedHeight removed and resize drags clamped, scaling works directly on the visible frame:
    // label growth sets the visible height (e.g. 20 -> grown), then scaling by f and 1/f is exact.
    for (const double angle: {0.0, 0.5}) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto s = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 120, 20, angle}, Color(0xff0000U), style);
        s->setLabel(makeLabel("line one\nline two\nline three"));
        const auto grown = s->getFrame();
        ASSERT_GT(grown.height, 25.0) << "label made the box grow";

        s->scale(150, 100, 1.0, 1.5, angle, false);
        const auto scaledUp = s->getFrame();
        EXPECT_NEAR(scaledUp.height, grown.height * 1.5, 1e-9);

        s->scale(150, 100, 1.0, 1.0 / 1.5, angle, false);
        const auto roundTrip = s->getFrame();
        EXPECT_NEAR(roundTrip.height, grown.height, 1e-9);
        EXPECT_NEAR(roundTrip.width, grown.width, 1e-9);
        EXPECT_NEAR(roundTrip.centre.x, grown.centre.x, 1e-9);
        EXPECT_NEAR(roundTrip.centre.y, grown.centre.y, 1e-9);
        EXPECT_NEAR(roundTrip.angle, grown.angle, 1e-12);
    }
}
