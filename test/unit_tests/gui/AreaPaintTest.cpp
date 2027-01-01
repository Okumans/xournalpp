/*
 * Xournal++
 *
 * Painting the drawing of an area: its limit of time, and the colors by their names
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "gui/blocks/AreaPaint.h"
#include "gui/blocks/Colors.h"
#include "model/Drawing.h"
#include "view/DrawingView.h"
#include "view/View.h"

namespace {

DrawingItem box(double x, double y, double w, double h) {
    DrawingItem item;
    item.type = DrawingItem::Type::Path;
    item.path = {PathStep::move(x, y), PathStep::line(x + w, y), PathStep::line(x + w, y + h), PathStep::line(x, y + h),
                 PathStep::close()};
    item.fill = Color(0xff0000U);
    item.fill->alpha = 255;
    return item;
}

std::shared_ptr<const Drawing> made(std::vector<DrawingItem> items) {
    Drawing::Problem problem;
    auto drawing = Drawing::make(std::move(items), problem, Drawing::AREA_LIMITS);
    EXPECT_TRUE(drawing) << problem.what;
    return drawing;
}

TEST(AreaPaint, paintsAtTheScaleOfTheScreen) {
    xoj::blocks::PaintJob job;
    job.drawing = made({box(0, 0, 10, 10)});
    job.width = 20;
    job.height = 30;
    job.scale = 2;
    xoj::blocks::paint(job);
    ASSERT_TRUE(job.pixels);
    EXPECT_EQ(cairo_image_surface_get_width(job.pixels.get()), 40);
    EXPECT_EQ(cairo_image_surface_get_height(job.pixels.get()), 60);
}

TEST(AreaPaint, aCancelledOrLatePaintingGivesNothing) {
    xoj::blocks::PaintJob job;
    job.drawing = made({box(0, 0, 10, 10)});
    job.width = job.height = 20;
    job.cancelled = true;
    xoj::blocks::paint(job);
    EXPECT_FALSE(job.pixels);
    job.cancelled = false;
    job.budget = std::chrono::milliseconds(0);
    xoj::blocks::paint(job);
    EXPECT_FALSE(job.pixels);
}

/// Stopping is asked between items, and between the pieces of one long line
TEST(AreaPaint, aPaintingStopsWhereItIsAsked) {
    DrawingItem line;
    line.type = DrawingItem::Type::Path;
    line.path.push_back(PathStep::move(0, 0));
    for (int i = 0; i < 5000; ++i) {
        line.path.push_back(PathStep::line(i % 100, (i * 7) % 90));
    }
    line.stroke = Color(0x000000U);
    line.stroke->alpha = 255;
    for (const auto& drawing: {made({box(0, 0, 9, 9), box(1, 1, 9, 9), box(2, 2, 9, 9)}), made({line})}) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 100, 100),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        int asked = 0;
        const auto context = xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_OVER, 1);
        EXPECT_FALSE(xoj::view::drawDrawing(*drawing, context, [&]() { return ++asked < 2; }));
        EXPECT_EQ(asked, 2);
    }
}

/// A line which lets through what is below it, long enough to be stroked in pieces: where the pieces meet, they do not
/// add up
TEST(AreaPaint, aLongTranslucentLineHasOneColorEverywhere) {
    DrawingItem line;
    line.type = DrawingItem::Type::Path;
    line.path.push_back(PathStep::move(0, 10));
    for (int i = 1; i <= 1000; ++i) {
        line.path.push_back(PathStep::line(i * 0.1, 10));
    }
    line.stroke = Color(0x000000U);
    line.stroke->alpha = 128;
    line.width = 6;
    xoj::blocks::PaintJob job;
    job.drawing = made({line});
    job.width = 100;
    job.height = 20;
    xoj::blocks::paint(job);
    ASSERT_TRUE(job.pixels);
    cairo_surface_flush(job.pixels.get());
    const auto* row = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(job.pixels.get()) +
                                                        10 * cairo_image_surface_get_stride(job.pixels.get()));
    for (int x = 1; x < 99; ++x) {
        ASSERT_NEAR(static_cast<int>(row[x] >> 24), 128, 1) << x;
    }
}

TEST(AreaPaint, aLongFilledPathIsNotCheap) {
    DrawingItem area = box(0, 0, 10, 10);
    for (int i = 0; i < 200; ++i) {
        area.path.insert(area.path.end() - 1, PathStep::line(i % 10, i % 9));
    }
    EXPECT_FALSE(xoj::blocks::isCheap(*made({area})));
}

/// The end of the program: the threads are told to stop and waited for. What comes later is painted again
TEST(AreaPaint, theEndWaitsForTheThreads) {
    std::atomic<bool> finished{false};
    std::atomic<int> arrived{0};
    xoj::blocks::test::setBeforePainting([&]() {
        ++arrived;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        finished = true;
    });
    const auto start = [&]() {
        auto job = std::make_shared<xoj::blocks::PaintJob>();
        job->drawing = made({box(0, 0, 10, 10)});
        job->width = job->height = 20;
        return xoj::blocks::paintBeside(job, []() {});
    };
    const auto arrives = [&](int n) {
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
             arrived < n && std::chrono::steady_clock::now() < end;) {
            std::this_thread::yield();
        }
        return arrived >= n;
    };
    ASSERT_TRUE(start());
    ASSERT_TRUE(arrives(1));
    xoj::blocks::endPaintings();
    EXPECT_TRUE(finished);
    EXPECT_EQ(xoj::blocks::countPaintingsBeside(), 0U);
    finished = false;
    ASSERT_TRUE(start());
    ASSERT_TRUE(arrives(2));
    xoj::blocks::endPaintings();
    EXPECT_TRUE(finished);
    xoj::blocks::test::setBeforePainting({});
}

TEST(AreaPaint, gradientsAndManyStepsAreNotCheap) {
    EXPECT_TRUE(xoj::blocks::isCheap(*made({box(0, 0, 10, 10)})));
    EXPECT_FALSE(xoj::blocks::isCheap(*made(std::vector<DrawingItem>(700, box(0, 0, 10, 10)))));
    DrawingItem filled = box(0, 0, 10, 10);
    filled.gradient = std::make_shared<DrawingGradient>(
            DrawingGradient{false, {0, 0}, {10, 10}, 0, {{0, *filled.fill}, {1, *filled.fill}}});
    filled.fill.reset();
    EXPECT_FALSE(xoj::blocks::isCheap(*made({filled})));
}

double luminance(const GdkRGBA& c) {
    const auto part = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(c.red) + 0.7152 * part(c.green) + 0.0722 * part(c.blue);
}
double contrast(const GdkRGBA& a, const GdkRGBA& b) {
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}

TEST(AreaPaint, everyNamedColorCanBeSeenOnThePanel) {
    for (const bool dark: {false, true}) {
        for (const bool high: {false, true}) {
            SCOPED_TRACE(std::string(dark ? "dark" : "light") + (high ? ", high contrast" : ""));
            const auto panel = xoj::blocks::namedColor("panel", dark, high);
            ASSERT_TRUE(panel);
            for (const auto& hue: xoj::blocks::HUES) {
                if (std::string(hue.name) == "accent") {
                    continue;  // that of the system, which a test without a display has none of
                }
                const auto color = xoj::blocks::namedColor(hue.name, dark, high);
                ASSERT_TRUE(color) << hue.name;
                EXPECT_GE(contrast(*color, *panel), 4.5) << hue.name;
            }
            for (const auto* name: {"text", "dimmed"}) {
                EXPECT_GE(contrast(*xoj::blocks::namedColor(name, dark, high), *panel), 4.5) << name;
            }
            EXPECT_GT(contrast(*xoj::blocks::namedColor("line", dark, high), *panel), 1.2);
            EXPECT_FALSE(xoj::blocks::namedColor("mauve", dark, high));
            EXPECT_FALSE(xoj::blocks::namedColor("", dark, high));
        }
    }
}

}  // namespace
