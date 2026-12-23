#include <cmath>
#include <cstdint>
#include <optional>

#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "control/settings/ThemePreset.h"
#include "gui/PageFrame.h"
#include "gui/ThemePreview.h"
#include "util/Color.h"
#include "util/raii/CairoWrappers.h"

#include "filesystem.h"

using xoj::theme::ThemePreview;

namespace {
constexpr int WIDTH = 176;
constexpr int HEIGHT = 112;
constexpr auto DARK = 0;
constexpr auto LIGHT = 1;

/// A built-in preset with the palette of the source tree
auto builtin(size_t n) -> ThemePreset {
    auto preset = ThemePresets::builtinPresets().at(n);
    preset.palette = fs::path(PROJECT_SOURCE_DIR) / "palettes" / preset.palette;
    return preset;
}

class Picture {
public:
    explicit Picture(const ThemePreview& preview, int width = WIDTH, int height = HEIGHT):
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height), xoj::util::adopt) {
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        preview.draw(cr.get(), width, height, 1);
        cairo_surface_flush(surface.get());
    }
    auto at(int x, int y) const -> Color {
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
        return Color(reinterpret_cast<const uint32_t*>(row)[x]);
    }
    auto count(Color color) const -> int {
        int n = 0;
        for (int y = 0; y < cairo_image_surface_get_height(surface.get()); ++y) {
            for (int x = 0; x < cairo_image_surface_get_width(surface.get()); ++x) {
                n += at(x, y) == color;
            }
        }
        return n;
    }

private:
    xoj::util::CairoSurfaceSPtr surface;
};

/// `color` with this opacity over an opaque one
auto over(Color color, double alpha, Color below) -> Color {
    auto mix = [&](uint8_t a, uint8_t b) { return static_cast<uint8_t>(std::lround(a * alpha + b * (1 - alpha))); };
    return Color(mix(color.red, below.red), mix(color.green, below.green), mix(color.blue, below.blue), 0xff);
}

void expectNear(Color actual, Color expected) {
    EXPECT_NEAR(actual.red, expected.red, 1);
    EXPECT_NEAR(actual.green, expected.green, 1);
    EXPECT_NEAR(actual.blue, expected.blue, 1);
}

void expectColorsOf(const ThemePreset& preset, std::optional<Color> accent) {
    const Picture picture{ThemePreview(preset, accent)};
    const auto g = ThemePreview::geometry(WIDTH, HEIGHT);
    auto role = [&](CanvasRole r) { return ThemePresets::resolveRole(preset, r, accent); };

    EXPECT_EQ(picture.at(1, HEIGHT - 1), preset.betweenPagesColor);
    EXPECT_EQ(picture.at(g.page.x + 2, g.page.y + 2), preset.pageColor);
    EXPECT_EQ(picture.at(g.nextPage.x + 2, g.nextPage.y + 2), preset.pageColor);

    // Only the current page has a frame, on all sides
    const Color frame = role(CanvasRole::PageBorder);
    const int middleX = g.page.x + g.page.width / 2;
    const int middleY = g.page.y + g.page.height / 2;
    for (int i = 1; i <= PageFrame::WIDTH; ++i) {
        EXPECT_EQ(picture.at(g.page.x - i, middleY), frame);
        EXPECT_EQ(picture.at(g.page.x + g.page.width - 1 + i, middleY), frame);
        EXPECT_EQ(picture.at(middleX, g.page.y - i), frame);
        EXPECT_EQ(picture.at(middleX, g.page.y + g.page.height - 1 + i), frame);
    }
    EXPECT_NE(picture.at(g.nextPage.x - 1, middleY), frame);

    // Filled and outlined
    const std::pair<CanvasRole, ThemePreview::Geometry::Rect> overlays[] = {
            {CanvasRole::Selection, g.selection},
            {CanvasRole::SearchHit, g.searchHit},
            {CanvasRole::SearchHitActive, g.searchHitActive}};
    for (const auto& [r, rect]: overlays) {
        EXPECT_EQ(picture.at(rect.x, rect.y + 2), role(r));
        expectNear(picture.at(rect.x + 1, rect.y + 1), over(role(r), CanvasColors::fillAlpha(r), preset.pageColor));
    }
    expectNear(picture.at(g.textSelection.x, g.textSelection.y),
               over(role(CanvasRole::TextSelection), CanvasColors::fillAlpha(CanvasRole::TextSelection),
                    preset.pageColor));
}
}  // namespace

TEST(ThemePreviewTest, showsTheColorsOfThePreset) {
    for (const auto n: {DARK, LIGHT}) {
        SCOPED_TRACE(n);
        expectColorsOf(builtin(n), std::nullopt);
    }
}

TEST(ThemePreviewTest, followsTheSystemAccent) {
    for (const auto n: {DARK, LIGHT}) {
        SCOPED_TRACE(n);
        expectColorsOf(builtin(n), Color(0xff9141acU));
    }
}

TEST(ThemePreviewTest, strokesHaveTheInksOfThePalette) {
    // The text is in the first ink
    const Color darkInk(0xffeceff4U);
    EXPECT_GT(Picture{ThemePreview(builtin(DARK), std::nullopt)}.count(darkInk), 50);
    EXPECT_GT(Picture{ThemePreview(builtin(LIGHT), std::nullopt)}.count(Colors::black), 50);

    auto swapped = builtin(LIGHT);
    swapped.palette = builtin(DARK).palette;
    const Picture picture{ThemePreview(swapped, std::nullopt)};
    EXPECT_GT(picture.count(darkInk), 50);
    EXPECT_EQ(picture.count(Colors::black), 0);
}

TEST(ThemePreviewTest, unusablePaletteFallsBackToTheDefault) {
    for (const fs::path& palette: {fs::path("/no/such/palette.gpl"), fs::path(),
                                   fs::path(PROJECT_SOURCE_DIR) / "CMakeLists.txt", fs::path(PROJECT_SOURCE_DIR)}) {
        SCOPED_TRACE(palette.string());
        auto preset = builtin(LIGHT);
        preset.palette = palette;
        EXPECT_GT(Picture{ThemePreview(preset, std::nullopt)}.count(Colors::black), 50);
    }
}

TEST(ThemePreviewTest, chromeIsLightOrDark) {
    const auto g = ThemePreview::geometry(WIDTH, HEIGHT);
    const auto at = [&](std::optional<ThemeVariant> variant, int x) {
        auto preset = builtin(LIGHT);
        preset.variant = variant;
        return Picture{ThemePreview(preset, std::nullopt)}.at(x, g.chrome.y + 1).red;
    };
    for (const int x: {1, WIDTH - 2}) {
        EXPECT_GT(at(THEME_VARIANT_FORCE_LIGHT, x), 200);
        EXPECT_LT(at(THEME_VARIANT_FORCE_DARK, x), 60);
    }
    // Following the system: both
    for (const std::optional<ThemeVariant> variant:
         {std::optional(THEME_VARIANT_USE_SYSTEM), std::optional<ThemeVariant>()}) {
        EXPECT_GT(at(variant, 1), 200);
        EXPECT_LT(at(variant, WIDTH - 2), 60);
    }
}

TEST(ThemePreviewTest, theShadowIsOptional) {
    const auto preset = builtin(LIGHT);
    const auto g = ThemePreview::geometry(WIDTH, HEIGHT);
    const int x = g.page.x + g.page.width / 2;
    const int y = g.page.y + g.page.height + PageFrame::WIDTH + 1;
    EXPECT_LT(Picture{ThemePreview(preset, std::nullopt, true)}.at(x, y).red, preset.betweenPagesColor.red);
    EXPECT_EQ(Picture{ThemePreview(preset, std::nullopt, false)}.at(x, y), preset.betweenPagesColor);
}

TEST(ThemePreviewTest, anySizeIsFilled) {
    const auto preset = builtin(LIGHT);
    for (const auto& [width, height]: {std::pair{1, 1}, {40, 10}, {72, 48}, {132, 104}, {600, 104}}) {
        SCOPED_TRACE(width);
        const Picture picture{ThemePreview(preset, std::nullopt), width, height};
        EXPECT_EQ(picture.at(0, height - 1).alpha, 0xff);
        EXPECT_EQ(picture.at(width - 1, height - 1).alpha, 0xff);
    }
    // Scaled down as a whole: the current page is still there, with room around it
    const Picture small{ThemePreview(preset, std::nullopt), 72, 48};
    EXPECT_GT(small.count(Colors::white), 100);
}
