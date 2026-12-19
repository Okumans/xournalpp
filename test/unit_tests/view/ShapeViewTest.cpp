#include <cstdint>  // for uint8_t
#include <vector>   // for vector

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/LineStyle.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"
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

Rendered render(const Shape& shape) {
    Rendered out{
            xoj::util::CairoSurfaceSPtr(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 200, 100), xoj::util::adopt)};
    xoj::util::CairoSPtr cr(cairo_create(out.surface.get()), xoj::util::adopt);
    xoj::view::ShapeView(&shape).draw(xoj::view::Context::createDefault(cr.get()));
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
    xoj::view::ShapeView(shape.get()).draw(xoj::view::Context::createDefault(cr.get()));

    const auto centre = out.at(100, 50);
    EXPECT_NEAR(centre.r, 128, 3);
    EXPECT_NEAR(centre.g, 128, 3);
    EXPECT_NEAR(centre.b, 128, 3);
    // The outline overlaps the fill: grouped, the overlap is not darker than the rest of the shape
    EXPECT_NEAR(out.at(50, 50).r, 128, 3);
}
