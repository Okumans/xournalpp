/*
 * Xournal++
 *
 * Phase D2 unit tests for LayoutMapper presentation mode policy,
 * Shadow direct pixel-buffer rendering, ElementView & BackgroundView zero-alloc dispatch.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "gui/LayoutMapper.h"
#include "gui/Shadow.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "util/Color.h"
#include "util/Matrix.h"
#include "util/raii/CairoWrappers.h"
#include "view/View.h"
#include "view/background/BackgroundView.h"

#include "filesystem.h"

namespace {

std::string makeSolidPngBytes(int w, int h, double r, double g, double b) {
    xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), r, g, b);
    cairo_paint(cr.get());

    std::string out;
    cairo_surface_write_to_png_stream(
            surf.get(),
            +[](void* closure, const unsigned char* data, unsigned int length) -> cairo_status_t {
                auto* buf = static_cast<std::string*>(closure);
                buf->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            &out);
    return out;
}

uint32_t readPixel(cairo_surface_t* surf, int x, int y) {
    cairo_surface_flush(surf);
    const auto* row = reinterpret_cast<const uint32_t*>(
            cairo_image_surface_get_data(surf) + static_cast<std::ptrdiff_t>(y) * cairo_image_surface_get_stride(surf));
    return row[x];
}

size_t countNonZeroPixels(cairo_surface_t* surf) {
    cairo_surface_flush(surf);
    const int w = cairo_image_surface_get_width(surf);
    const int h = cairo_image_surface_get_height(surf);
    const int stride = cairo_image_surface_get_stride(surf);
    const uint8_t* data = cairo_image_surface_get_data(surf);
    size_t count = 0;
    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + static_cast<std::ptrdiff_t>(y) * stride);
        for (int x = 0; x < w; ++x) {
            if (row[x] != 0) {
                ++count;
            }
        }
    }
    return count;
}

TEST(PhaseD2LayoutShadowViewTest, LayoutMapperPresentationVsGridPolicies) {
    Settings settings(fs::path{});
    settings.setPresentationMode(false);
    settings.setViewFixedRows(false);
    settings.setViewColumns(2);
    settings.setViewLayoutVert(false);
    settings.setViewLayoutR2L(false);
    settings.setViewLayoutB2T(false);
    settings.setShowPairedPages(false);

    LayoutMapper mapper;
    mapper.configureFromSettings(5, &settings, 2);
    EXPECT_FALSE(mapper.isPresentationMode());
    EXPECT_EQ(mapper.getActivePage(), std::nullopt);
    EXPECT_EQ(mapper.getColumns(), 2U);
    EXPECT_EQ(mapper.getRows(), 3U);
    EXPECT_EQ(mapper.at(0), (GridPosition{0, 0}));
    EXPECT_EQ(mapper.at(1), (GridPosition{1, 0}));
    EXPECT_EQ(mapper.at(2), (GridPosition{0, 1}));
    EXPECT_EQ(mapper.at(4), (GridPosition{0, 2}));
    EXPECT_EQ(mapper.at(5), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{1, 2}), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{2, 0}), std::nullopt);  // must not wrap to next row
    EXPECT_EQ(mapper.getRelativePage(1, 1, 0), std::nullopt);
    EXPECT_EQ(mapper.getRelativePage(1, -1, 0), 0U);
    EXPECT_EQ(mapper.getRelativePage(1, 0, 1), 3U);

    // Paired pages + vertical layout
    settings.setShowPairedPages(true);
    settings.setViewLayoutVert(true);
    settings.setViewFixedRows(true);
    settings.setViewRows(2);
    mapper.configureFromSettings(5, &settings, 0);
    EXPECT_TRUE(mapper.isPairedPages());
    EXPECT_EQ(mapper.getColumns(), 4U);
    EXPECT_EQ(mapper.getRows(), 2U);

    // Presentation mode overrides grid, paired pages, and maps only activePage to (0, 0)
    settings.setPresentationMode(true);
    mapper.configureFromSettings(5, &settings, 2);
    EXPECT_TRUE(mapper.isPresentationMode());
    EXPECT_FALSE(mapper.isPairedPages());
    EXPECT_EQ(mapper.getColumns(), 1U);
    EXPECT_EQ(mapper.getRows(), 1U);
    EXPECT_EQ(mapper.getActivePage(), 2U);
    EXPECT_EQ(mapper.at(2), (GridPosition{0, 0}));
    EXPECT_EQ(mapper.at(0), std::nullopt);
    EXPECT_EQ(mapper.at(1), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{0, 0}), 2U);
    EXPECT_EQ(mapper.at(GridPosition{1, 0}), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{0, 1}), std::nullopt);
    EXPECT_EQ(mapper.getRelativePage(2, 0, 1), 3U);
    EXPECT_EQ(mapper.getRelativePage(2, 0, -1), 1U);
    EXPECT_EQ(mapper.getRelativePage(2, 1, 0), std::nullopt);
    EXPECT_EQ(mapper.getRelativePage(0, 0, -1), std::nullopt);
    EXPECT_EQ(mapper.getRelativePage(4, 0, 1), std::nullopt);

    // Switching presented page updates mappings cleanly
    EXPECT_TRUE(mapper.setActivePage(4));
    EXPECT_FALSE(mapper.setActivePage(4));
    EXPECT_EQ(mapper.getActivePage(), 4U);
    EXPECT_EQ(mapper.at(4), (GridPosition{0, 0}));
    EXPECT_EQ(mapper.at(2), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{0, 0}), 4U);

    // Out-of-bounds active page clamps safely
    mapper.configureFromSettings(3, &settings, 99);
    EXPECT_EQ(mapper.getActivePage(), 2U);

    // Empty document in presentation mode
    mapper.configureFromSettings(0, &settings, 0);
    EXPECT_TRUE(mapper.isPresentationMode());
    EXPECT_EQ(mapper.getColumns(), 1U);
    EXPECT_EQ(mapper.getRows(), 1U);
    EXPECT_EQ(mapper.getActivePage(), std::nullopt);
    EXPECT_EQ(mapper.at(GridPosition{0, 0}), std::nullopt);
}

/// Alpha (0..255) the shadow layers give at (dx, dy) from the top left corner of a w x h page, at a pixel centre.
/// Each layer: offset y, blur, spread, opacity, as a CSS box-shadow with square corners (blur = two sigmas).
double expectedShadowAlpha(double dx, double dy, double w, double h) {
    if (dx > 0 && dx < w && dy > 0 && dy < h) {
        return 0.0;  // Outset: nothing under the page
    }
    struct Layer {
        double offsetY, blur, spread, opacity;
    };
    const auto covered = [](double p, double from, double to, double blur) {
        if (blur == 0) {
            return p > from && p < to ? 1.0 : 0.0;
        }
        const double k = std::sqrt(2.0) / blur;  // 1 / (sigma * sqrt(2))
        return 0.5 * (std::erf((p - from) * k) - std::erf((p - to) * k));
    };
    double rest = 1.0;
    for (const Layer& l: {Layer{0, 0, 1, 0.06}, Layer{1, 3, 0, 0.10}, Layer{2, 10, 0, 0.10}}) {
        const double a = l.opacity * covered(dx, -l.spread, w + l.spread, l.blur) *
                         covered(dy, l.offsetY - l.spread, h + l.offsetY + l.spread, l.blur);
        rest *= 1.0 - a;
    }
    return 255.0 * (1.0 - rest);
}

constexpr int SHADOW_PAGE_X = 30;
constexpr int SHADOW_PAGE_Y = 30;

xoj::util::CairoSurfaceSPtr paintShadow(int pw, int ph, int scale) {
    xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (pw + 2 * SHADOW_PAGE_X) * scale,
                                                                (ph + 2 * SHADOW_PAGE_Y) * scale),
                                     xoj::util::adopt);
    cairo_surface_set_device_scale(surf.get(), scale, scale);
    xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
    Shadow::drawShadow(cr.get(), SHADOW_PAGE_X, SHADOW_PAGE_Y, pw, ph, scale);
    cairo_surface_flush(surf.get());
    return surf;
}

TEST(PhaseD2LayoutShadowViewTest, ShadowMarginsCoverTheLayers) {
    EXPECT_EQ(Shadow::getShadowTopLeftSize(), 10);      // left: blur 10 (the top needs only 8)
    EXPECT_EQ(Shadow::getShadowBottomRightSize(), 12);  // bottom: blur 10 + offset 2 (the right needs only 10)
}

/// Sizes below 30 are smaller than the corner pieces and take the other way of drawing
TEST(PhaseD2LayoutShadowViewTest, ShadowPixelsMatchTheLayers) {
    for (const int scale: {1, 2}) {
        for (const auto& [pw, ph]: {std::pair{300, 80}, std::pair{26, 26}, std::pair{7, 40}, std::pair{40, 3}}) {
            auto surf = paintShadow(pw, ph, scale);
            const int tl = Shadow::getShadowTopLeftSize();
            const int br = Shadow::getShadowBottomRightSize();
            double worst = 0;
            for (int y = 0; y < (ph + 2 * SHADOW_PAGE_Y) * scale; ++y) {
                for (int x = 0; x < (pw + 2 * SHADOW_PAGE_X) * scale; ++x) {
                    const uint32_t pixel = readPixel(surf.get(), x, y);
                    const double dx = (x + 0.5) / scale - SHADOW_PAGE_X;
                    const double dy = (y + 0.5) / scale - SHADOW_PAGE_Y;
                    if ((dx > 0 && dx < pw && dy > 0 && dy < ph) || dx < -tl || dy < -tl || dx > pw + br ||
                        dy > ph + br) {
                        ASSERT_EQ(pixel, 0U) << pw << "x" << ph << " @" << scale << ": " << x << "," << y;
                        continue;
                    }
                    // The shadow colour is rgb(0 0 6): nearly all of a pixel is its alpha
                    EXPECT_LE(pixel & 0x00ffff00U, 0U);
                    worst = std::max(worst, std::abs((pixel >> 24) - expectedShadowAlpha(dx, dy, pw, ph)));
                }
            }
            // Images hold 2 samples per pixel: at 1x a pixel is their mean, and what is below 1 level is cut off
            EXPECT_LE(worst, 1.5) << pw << "x" << ph << " @" << scale;
        }
    }
}

TEST(PhaseD2LayoutShadowViewTest, ElementViewZeroAllocDispatchRendersAllElementTypes) {
    // Stroke
    {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        auto ctx = xoj::view::Context::createDefault(cr.get());

        Stroke stroke;
        stroke.setToolType(StrokeTool::PEN);
        stroke.setColor(Colors::red);
        stroke.setWidth(3.0);
        stroke.addPoint(Point(8.0, 8.0));
        stroke.addPoint(Point(52.0, 52.0));

        xoj::view::ElementView::drawElement(&stroke, ctx);
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }

    // Text
    {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 128, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        auto ctx = xoj::view::Context::createDefault(cr.get());

        Text text;
        text.setTransformation(xoj::util::Matrix::TRANSLATION(8.0, 8.0));
        text.setColor(Colors::black);
        text.setText("PhaseD2");

        xoj::view::ElementView::drawElement(&text, ctx);
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }

    // Image
    {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        auto ctx = xoj::view::Context::createDefault(cr.get());

        Image image;
        image.setTransformation(xoj::util::Matrix::TRANSLATION(4.0, 4.0));
        image.setImage(makeSolidPngBytes(16, 16, 0.0, 0.8, 0.2));
        ASSERT_FALSE(image.renderBuffer().has_value());

        xoj::view::ElementView::drawElement(&image, ctx);
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }

    // TexImage (PNG-backed path)
    {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        auto ctx = xoj::view::Context::createDefault(cr.get());

        TexImage tex;
        tex.setTransformation(xoj::util::Matrix::TRANSLATION(4.0, 4.0));
        ASSERT_TRUE(tex.loadData(makeSolidPngBytes(16, 16, 0.9, 0.4, 0.0)));

        xoj::view::ElementView::drawElement(&tex, ctx);
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }

    // Link
    {
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 128, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        auto ctx = xoj::view::Context::createDefault(cr.get());

        Link link;
        link.setTransformation(xoj::util::Matrix::TRANSLATION(6.0, 6.0));
        link.setColor(Colors::black);
        link.setText("Xournal++");
        link.setLink(std::make_shared<UrlTarget>("https://xournalpp.github.io"));

        xoj::view::ElementView::drawElement(&link, ctx);
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }
}

TEST(PhaseD2LayoutShadowViewTest, BackgroundViewZeroAllocDispatchHandlesRuledAndUnknownTypes) {
    for (PageTypeFormat fmt:
         {PageTypeFormat::Plain, PageTypeFormat::Ruled, PageTypeFormat::Lined, PageTypeFormat::Graph,
          PageTypeFormat::Staves, PageTypeFormat::Dotted, PageTypeFormat::IsoGraph, PageTypeFormat::IsoDotted}) {
        PageType pt(fmt);
        EXPECT_TRUE(xoj::view::BackgroundView::isSupportedRuledFormat(pt));
        xoj::util::CairoSurfaceSPtr surf(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surf.get()), xoj::util::adopt);
        EXPECT_TRUE(xoj::view::BackgroundView::drawRuled(cr.get(), 64.0, 64.0, Colors::white, pt, 1.0));
        EXPECT_GT(countNonZeroPixels(surf.get()), 0U);
    }

    EXPECT_FALSE(xoj::view::BackgroundView::isSupportedRuledFormat(PageType(PageTypeFormat::Image)));
    EXPECT_FALSE(xoj::view::BackgroundView::isSupportedRuledFormat(PageType(PageTypeFormat::Pdf)));
}

}  // namespace
