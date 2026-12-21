#include <cmath>
#include <cstdint>

#include <cairo.h>
#include <gtest/gtest.h>

#include "gui/PenCursor.h"

namespace {

struct PixelStats {
    int nonTransparent = 0;
    int bright = 0;
    int dark = 0;
    int minX = 0;
    int maxX = -1;
    int minY = 0;
    int maxY = -1;
};

PixelStats inspectSurface(cairo_surface_t* surface) {
    cairo_surface_flush(surface);
    const int w = cairo_image_surface_get_width(surface);
    const int h = cairo_image_surface_get_height(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const auto* data = cairo_image_surface_get_data(surface);

    PixelStats stats;
    stats.minX = w;
    stats.minY = h;

    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
        for (int x = 0; x < w; ++x) {
            const uint32_t px = row[x];
            const uint8_t a = static_cast<uint8_t>((px >> 24U) & 0xFFU);
            if (a < 20) {
                continue;
            }
            // Un-premultiply ARGB32
            const double r = std::min(255.0, ((px >> 16U) & 0xFFU) * 255.0 / a);
            const double g = std::min(255.0, ((px >> 8U) & 0xFFU) * 255.0 / a);
            const double b = std::min(255.0, (px & 0xFFU) * 255.0 / a);
            const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;

            stats.nonTransparent++;
            if (luma > 190.0) {
                stats.bright++;
            } else if (luma < 70.0) {
                stats.dark++;
            }
            stats.minX = std::min(stats.minX, x);
            stats.maxX = std::max(stats.maxX, x);
            stats.minY = std::min(stats.minY, y);
            stats.maxY = std::max(stats.maxY, y);
        }
    }
    return stats;
}

}  // namespace

TEST(PenCursorTest, DiameterScalesWithThicknessAndZoomAndCapsAt90) {
    EXPECT_DOUBLE_EQ(xoj::gui::penCursorDiameter(2.0, 1.0), 2.0);
    EXPECT_DOUBLE_EQ(xoj::gui::penCursorDiameter(2.0, 3.0), 6.0);
    EXPECT_DOUBLE_EQ(xoj::gui::penCursorDiameter(50.0, 2.5), 90.0);
}

TEST(PenCursorTest, DotSizeScalesWithThicknessAndZoom) {
    xoj::gui::PenCursorParams small;
    small.thickness = 2.0;
    small.zoom = 1.0;
    small.colorRgb = 0x3366FFU;

    xoj::gui::PenCursorParams medium = small;
    medium.thickness = 8.0;
    medium.zoom = 1.0;

    xoj::gui::PenCursorParams zoomed = medium;
    zoomed.zoom = 2.0;

    auto sImg = xoj::gui::createPenCursorImage(small);
    auto mImg = xoj::gui::createPenCursorImage(medium);
    auto zImg = xoj::gui::createPenCursorImage(zoomed);

    ASSERT_NE(sImg.surface.get(), nullptr);
    ASSERT_NE(mImg.surface.get(), nullptr);
    ASSERT_NE(zImg.surface.get(), nullptr);

    const int sW = cairo_image_surface_get_width(sImg.surface.get());
    const int mW = cairo_image_surface_get_width(mImg.surface.get());
    const int zW = cairo_image_surface_get_width(zImg.surface.get());
    EXPECT_LT(sW, mW);
    EXPECT_LT(mW, zW);

    const auto sStats = inspectSurface(sImg.surface.get());
    const auto mStats = inspectSurface(mImg.surface.get());
    const auto zStats = inspectSurface(zImg.surface.get());
    EXPECT_LT(sStats.maxX - sStats.minX, mStats.maxX - mStats.minX);
    EXPECT_LT(mStats.maxX - mStats.minX, zStats.maxX - zStats.minX);

    // Ensure margin prevents clipping at surface edges
    EXPECT_GT(zStats.minX, 0);
    EXPECT_GT(zStats.minY, 0);
    EXPECT_LT(zStats.maxX, zW - 1);
    EXPECT_LT(zStats.maxY, cairo_image_surface_get_height(zImg.surface.get()) - 1);
}

TEST(PenCursorTest, ContrastRingPresentForBlackWhiteAndVeryFine) {
    for (const auto& [name, rgb, thickness]:
         {std::tuple{"black", 0x000000U, 2.26}, std::tuple{"white", 0xFFFFFFU, 2.26},
          std::tuple{"very_fine", 0x000000U, 0.42}}) {
        SCOPED_TRACE(name);
        xoj::gui::PenCursorParams p;
        p.thickness = thickness;
        p.zoom = 1.0;
        p.colorRgb = rgb;
        p.alpha = 1.0;
        p.cursorType = STYLUS_CURSOR_DOT;

        auto img = xoj::gui::createPenCursorImage(p);
        ASSERT_NE(img.surface.get(), nullptr);
        const auto stats = inspectSurface(img.surface.get());
        EXPECT_GT(stats.bright, 0) << "Expected outer light contrast ring pixels";
        EXPECT_GT(stats.dark, 0) << "Expected inner dark contrast ring pixels";

        const int w = cairo_image_surface_get_width(img.surface.get());
        const int h = cairo_image_surface_get_height(img.surface.get());
        EXPECT_GT(stats.minX, 0);
        EXPECT_GT(stats.minY, 0);
        EXPECT_LT(stats.maxX, w - 1);
        EXPECT_LT(stats.maxY, h - 1);
    }
}

TEST(PenCursorTest, BigCursorAndHighlightKeepLargeCanvas) {
    xoj::gui::PenCursorParams p;
    p.thickness = 2.0;
    p.zoom = 1.0;
    p.colorRgb = 0xFF0000U;
    p.cursorType = STYLUS_CURSOR_BIG;
    p.highlightPosition = true;
    p.highlightColorArgb = 0x40FFFF00U;
    p.highlightRadius = 20.0;
    p.highlightBorderColorArgb = 0xFF000000U;
    p.highlightBorderWidth = 1.0;

    auto img = xoj::gui::createPenCursorImage(p);
    ASSERT_NE(img.surface.get(), nullptr);
    EXPECT_GE(cairo_image_surface_get_width(img.surface.get()), 90);
    EXPECT_GE(cairo_image_surface_get_height(img.surface.get()), 90);
}
