#include <algorithm>  // for min, max
#include <cmath>      // for floor, ceil
#include <cstdint>    // for uint8_t
#include <memory>     // for unique_ptr
#include <string>     // for string
#include <vector>     // for vector

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/LineStyle.h"
#include "model/Shape.h"
#include "model/ShapeLabelLayout.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"
#include "view/HiddenElements.h"
#include "view/ShapeView.h"
#include "view/View.h"

namespace {
struct Rendered {
    xoj::util::CairoSurfaceSPtr surface;
    struct Px {
        int a, r, g, b;
    };
    Px at(int x, int y) const {
        cairo_surface_flush(surface.get());
        const auto* data = cairo_image_surface_get_data(surface.get());
        const auto* p = reinterpret_cast<const uint32_t*>(data + y * cairo_image_surface_get_stride(surface.get())) + x;
        const uint32_t v = *p;
        // Premultiplied ARGB32; un-premultiply for comparison
        const int a = int(v >> 24U);
        auto un = [a](uint32_t c) { return a == 0 ? 0 : int(c * 255U / uint32_t(a)); };
        return {a, un((v >> 16U) & 0xffU), un((v >> 8U) & 0xffU), un(v & 0xffU)};
    }
};

Rendered render(const Shape& shape, const xoj::view::HiddenElements* hidden = nullptr) {
    Rendered out{
            xoj::util::CairoSurfaceSPtr(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 100), xoj::util::adopt)};
    xoj::util::CairoSPtr cr(cairo_create(out.surface.get()), xoj::util::adopt);
    auto ctx = xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY);
    ctx.hidden = hidden;
    xoj::view::ShapeView(&shape).draw(ctx);
    return out;
}
}  // namespace

TEST(ShapeView, DrawsStrokeColourOnOutline) {
    ShapeStyle style;
    style.width = 4;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 100, 50, 0}, Color(0xff0000U), style);
    auto img = render(*shape);
    auto edge = img.at(50, 50);
    EXPECT_NEAR(edge.r, 255, 10);
    EXPECT_NEAR(edge.g, 0, 10);
    EXPECT_NEAR(edge.b, 0, 10);
    EXPECT_NEAR(edge.a, 255, 10);
    EXPECT_EQ(img.at(100, 50).a, 0);
}

TEST(ShapeView, FillsWithFillColour) {
    ShapeStyle style;
    style.width = 4;
    style.fill = Color(0x800000ffU);
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 100, 50, 0}, Color(0xff0000U), style);
    auto px = render(*shape).at(100, 50);
    EXPECT_GT(px.b, 100);
    EXPECT_NEAR(px.a, 128, 10);
}

TEST(ShapeView, DashedLineStyleLeavesGaps) {
    ShapeStyle style;
    style.width = 4;
    style.lineStyle.setDashes({10.0, 10.0});
    auto shape = Shape::makeLinear(ShapeKind::Line, {{0, 50}, {200, 50}}, Color(0xff0000U), style);
    auto img = render(*shape);
    bool coloured = false, gap = false;
    for (int x = 0; x < 200; ++x) {
        (img.at(x, 50).a > 128 ? coloured : gap) = true;
    }
    EXPECT_TRUE(coloured);
    EXPECT_TRUE(gap);
}

TEST(ShapeView, HalfOpacityHalvesCoverage) {
    ShapeStyle style;
    style.width = 4;
    style.fill = Color(0xff000000U);  // opaque black
    style.opacity = 0.5;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 100, 50, 0}, Color(0x000000U), style);

    Rendered out{
            xoj::util::CairoSurfaceSPtr(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 100), xoj::util::adopt)};
    xoj::util::CairoSPtr cr(cairo_create(out.surface.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), 1, 1, 1);
    cairo_paint(cr.get());
    xoj::view::ShapeView(shape.get()).draw(xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY));

    const auto centre = out.at(100, 50);
    EXPECT_NEAR(centre.r, 128, 3);
    EXPECT_NEAR(centre.g, 128, 3);
    EXPECT_NEAR(centre.b, 128, 3);
    // The outline overlaps the fill: grouped, the overlap is not darker than the rest of the shape
    EXPECT_NEAR(out.at(50, 50).r, 128, 3);
}

namespace {
std::unique_ptr<Text> makeLabel(const std::string& text) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", 14));
    t->setAlignment(TextAlignment::CENTER);
    t->setColor(Color(0x000000U));
    t->setText(text);
    return t;
}

bool isDark(const Rendered::Px& p) { return p.a > 128 && p.r < 90 && p.g < 90 && p.b < 90; }
bool isRed(const Rendered::Px& p) { return p.a > 128 && p.r > 200 && p.g < 60 && p.b < 60; }
}  // namespace

TEST(ShapeView, LabelIsDrawnCentred) {
    ShapeStyle style;
    style.width = 2;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 160, 80, 0}, Color(0xff0000U), style);
    shape->setLabel(makeLabel("Hi there"));
    const auto img = render(*shape);

    // Inner box of the rectangle: 6 pt of padding all round
    const int x0 = 20 + int(xoj::shape::LABEL_PADDING), x1 = 180 - int(xoj::shape::LABEL_PADDING);
    const int y0 = 10 + int(xoj::shape::LABEL_PADDING), y1 = 90 - int(xoj::shape::LABEL_PADDING);
    int minX = 1000, maxX = -1, minY = 1000, maxY = -1, dark = 0;
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 200; ++x) {
            if (isDark(img.at(x, y))) {
                ++dark;
                EXPECT_TRUE(x >= x0 && x < x1 && y >= y0 && y < y1)
                        << "dark pixel outside the inner box " << x << "," << y;
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
        }
    }
    ASSERT_GT(dark, 20);
    EXPECT_NEAR((minX + maxX) / 2.0, 100, 4);
    EXPECT_NEAR((minY + maxY) / 2.0, 50, 6);
}

TEST(ShapeView, LabelIsNotDrawnWhileItIsEdited) {
    ShapeStyle style;
    style.width = 2;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 160, 80, 0}, Color(0xff0000U), style);
    shape->setLabel(makeLabel("Hi there"));
    const xoj::view::HiddenElements hidden({}, {shape.get()});
    const auto img = render(*shape, &hidden);
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 200; ++x) {
            EXPECT_FALSE(isDark(img.at(x, y)));
        }
    }
}

TEST(ShapeView, LabelFollowsTheShapeOpacity) {
    ShapeStyle style;
    style.width = 2;
    style.opacity = 0.5;
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 50}, 160, 80, 0}, Color(0xff0000U), style);
    shape->setLabel(makeLabel("MMMM"));
    const auto img = render(*shape);
    int maxAlpha = 0;
    for (int y = 16; y < 84; ++y) {
        for (int x = 26; x < 174; ++x) {
            maxAlpha = std::max(maxAlpha, img.at(x, y).a);
        }
    }
    EXPECT_GT(maxAlpha, 100);
    EXPECT_LT(maxAlpha, 140);
}

TEST(ShapeView, LineClippedAroundLabel) {
    ShapeStyle style;
    style.width = 2;
    auto shape = Shape::makeLinear(ShapeKind::Line, {{0, 50}, {200, 50}}, Color(0xff0000U), style);
    shape->setLabel(makeLabel("MID"));
    const auto box = shape->getLabel()->getBoundingBox();
    const double gap = xoj::shape::LINEAR_LABEL_GAP;
    // Strictly inside the gap rectangle, leaving a pixel for anti-aliasing
    const int gx0 = int(std::ceil(box.x - gap)) + 1, gx1 = int(std::floor(box.x + box.width + gap)) - 1;
    const int gy0 = int(std::ceil(box.y - gap)) + 1, gy1 = int(std::floor(box.y + box.height + gap)) - 1;
    ASSERT_GT(gx1 - gx0, 10);
    ASSERT_LT(gx0, 100);
    ASSERT_GT(gx1, 100);

    const xoj::view::HiddenElements hidden({}, {shape.get()});
    for (const bool editing: {false, true}) {
        const auto img = render(*shape, editing ? &hidden : nullptr);
        int lineOutside = 0;
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 200; ++x) {
                if (!isRed(img.at(x, y))) {
                    continue;
                }
                const bool inGap = x >= gx0 && x < gx1 && y >= gy0 && y < gy1;
                EXPECT_FALSE(inGap) << "line pixel inside the gap rectangle " << x << "," << y;
                ++lineOutside;
            }
        }
        EXPECT_GT(lineOutside, 100);
        // The line runs right up to the gap on both sides
        EXPECT_TRUE(isRed(img.at(gx0 - 3, 50)));
        EXPECT_TRUE(isRed(img.at(gx1 + 3, 50)));
        EXPECT_TRUE(isRed(img.at(5, 50)));
        EXPECT_TRUE(isRed(img.at(195, 50)));
    }
}
