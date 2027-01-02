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
    // With a filling too: asked between the filling and the pieces of the line
    DrawingItem filled = line;
    filled.fill = Color(0xff0000U);
    filled.fill->alpha = 255;
    DrawingItem translucent = filled;
    translucent.stroke->alpha = 128;
    for (const auto& drawing: {made({box(0, 0, 9, 9), box(1, 1, 9, 9), box(2, 2, 9, 9)}), made({line}), made({filled}),
                               made({translucent})}) {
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

/// The end of the program does not wait for the rest of a long line, also if its path is filled
TEST(AreaPaint, theEndIsNotHeldUpByALongFilledLine) {
    DrawingItem line;
    line.type = DrawingItem::Type::Path;
    line.path.push_back(PathStep::move(0, 0));
    uint32_t random = 1;
    const auto next = [&random]() { return (random = random * 1664525U + 1013904223U) >> 16; };
    for (int i = 0; i < 9990; ++i) {
        const double x = next() % 600;
        line.path.push_back(PathStep::line(x, next() % 2000));
    }
    line.stroke = Color(0x0000ffU);
    line.stroke->alpha = 255;
    line.width = 2;
    line.fill = Color(0xff0000U);
    line.fill->alpha = 255;
    const auto job = [drawing = made({line})]() {
        auto job = std::make_shared<xoj::blocks::PaintJob>();
        job->drawing = drawing;
        job->width = 600;
        job->height = 2000;
        job->scale = 2;
        job->budget = std::chrono::minutes(5);
        return job;
    };
    using Clock = std::chrono::steady_clock;
    const auto whole = job();
    auto from = Clock::now();
    xoj::blocks::paint(*whole);
    const auto all = Clock::now() - from;
    ASSERT_TRUE(whole->pixels);

    std::atomic<int> arrived{0};
    xoj::blocks::test::setBeforePainting([&]() { ++arrived; });
    ASSERT_TRUE(xoj::blocks::paintBeside(job(), []() {}));
    while (!arrived) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // well into the painting
    from = Clock::now();
    xoj::blocks::endPaintings();
    const auto ending = Clock::now() - from;
    xoj::blocks::test::setBeforePainting({});
    // What is left is the one filling, a small part of the whole
    EXPECT_LT(ending, all / 2) << "ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(ending).count()
                               << " of " << std::chrono::duration_cast<std::chrono::milliseconds>(all).count();
}

/// The group of a translucent line is no larger than the line, not as large as what is painted on
TEST(AreaPaint, theLayerOfATranslucentLineIsAsSmallAsTheLine) {
    DrawingItem line;
    line.type = DrawingItem::Type::Path;
    line.path.push_back(PathStep::move(100, 100));
    for (int i = 1; i <= 300; ++i) {
        line.path.push_back(PathStep::line(100 + i * 0.1, 100 + i % 10));
    }
    line.stroke = Color(0x000000U);
    line.stroke->alpha = 128;
    line.width = 4;
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1000, 800), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    double left = 0, top = 0, right = 0, bottom = 0;
    EXPECT_TRUE(xoj::view::drawDrawing(*made({line}),
                                       xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_OVER, 1), [&]() {
                                           if (cairo_get_group_target(cr.get()) != surface.get()) {
                                               cairo_clip_extents(cr.get(), &left, &top, &right, &bottom);
                                           }
                                           return true;
                                       }));
    // Around the line, with half its width and a few pixels
    EXPECT_GE(left, 92);
    EXPECT_LE(left, 98);
    EXPECT_GE(top, 92);
    EXPECT_LE(top, 98);
    EXPECT_GE(right, 132);
    EXPECT_LE(right, 138);
    EXPECT_GE(bottom, 111);
    EXPECT_LE(bottom, 117);
}

/// A picture takes the time which goes with its own size, however small it is shown
TEST(AreaPaint, aLargePictureIsNotCheap) {
    const auto picture = [](int side) {
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side),
                                            xoj::util::adopt);
        auto bytes = std::make_shared<std::string>();
        cairo_surface_write_to_png_stream(
                surface.get(),
                [](void* out, const unsigned char* data, unsigned int length) {
                    static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(data), length);
                    return CAIRO_STATUS_SUCCESS;
                },
                bytes.get());
        DrawingItem item;
        item.type = DrawingItem::Type::Image;
        item.image = std::move(bytes);
        item.box = {0, 0, 10, 10};
        return item;
    };
    EXPECT_TRUE(xoj::blocks::isCheap(*made({picture(900)})));
    EXPECT_FALSE(xoj::blocks::isCheap(*made({picture(1100)})));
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

TEST(AreaPaint, overlayPaintsOnlyClippedBox) {
    const auto drawing = made({box(30, 40, 10, 12)});
    const auto painted = xoj::blocks::paintOverlay(*drawing, 200, 150, 2.0);
    ASSERT_TRUE(painted.pixels);
    EXPECT_GE(painted.x, 28);
    EXPECT_LE(painted.x, 30);
    EXPECT_GE(painted.y, 38);
    EXPECT_LE(painted.y, 40);
    EXPECT_LE(painted.width, 16);
    EXPECT_LE(painted.height, 18);
    EXPECT_EQ(cairo_image_surface_get_width(painted.pixels.get()), painted.width * 2);
    EXPECT_EQ(cairo_image_surface_get_height(painted.pixels.get()), painted.height * 2);
    // An item completely outside the area produces no surface
    const auto outside = made({box(300, 300, 10, 10)});
    EXPECT_FALSE(xoj::blocks::paintOverlay(*outside, 200, 150, 1.0).pixels);
}

TEST(AreaPaint, overlayRefusesHeavyDrawingsQuickly) {
    const auto zig = [](size_t n) {
        std::vector<PathStep> steps;
        steps.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const double x = static_cast<double>((i * 7919) % 480);
            const double y = static_cast<double>((i * 104729) % 2000);
            steps.push_back(i == 0 ? PathStep::move(x, y) : PathStep::line(x, y));
        }
        return steps;
    };
    DrawingItem filled;
    filled.type = DrawingItem::Type::Path;
    filled.path = zig(3990);
    filled.fill = Color(0xff0000U);
    filled.fill->alpha = 255;

    DrawingItem both = filled;
    both.stroke = Color(0x0000ffU);
    both.stroke->alpha = 255;
    both.width = 3;

    DrawingItem line;
    line.type = DrawingItem::Type::Path;
    line.path = zig(3990);
    line.stroke = Color(0x0000ffU);
    line.stroke->alpha = 255;
    line.width = 3;

    DrawingItem cross;
    cross.type = DrawingItem::Type::Path;
    cross.path = {PathStep::move(0, 50), PathStep::line(480, 50)};
    cross.stroke = Color(0xff0000U);
    cross.stroke->alpha = 255;

    std::vector<DrawingItem> gradients;
    for (int i = 0; i < 40; ++i) {
        DrawingItem g = box(0, 0, 480, 2000);
        g.fill.reset();
        Color c1(0xff0000U);
        c1.alpha = 128;
        Color c2(0x0000ffU);
        c2.alpha = 25;
        g.gradient =
                std::make_shared<DrawingGradient>(DrawingGradient{true, {200, 900}, {0, 0}, 1000, {{0, c1}, {1, c2}}});
        gradients.push_back(std::move(g));
    }

    auto measure = [&](const std::shared_ptr<const Drawing>& d) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto out = xoj::blocks::paintOverlay(*d, 480, 2000, 2.0);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
        return std::pair{ms, out};
    };

    const auto [crossMs, crossOut] = measure(made({cross}));
    EXPECT_TRUE(crossOut.pixels);
    EXPECT_EQ(crossOut.status, xoj::blocks::OverlayStatus::OK);
    EXPECT_LT(crossMs.count(), 25);

    // 4000x4000 picture
    xoj::util::CairoSurfaceSPtr bigSurf(cairo_image_surface_create(CAIRO_FORMAT_RGB24, 4000, 4000), xoj::util::adopt);
    auto bigBytes = std::make_shared<std::string>();
    cairo_surface_write_to_png_stream(
            bigSurf.get(),
            [](void* out, const unsigned char* data, unsigned int length) {
                static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            bigBytes.get());
    DrawingItem picture;
    picture.type = DrawingItem::Type::Image;
    picture.image = std::move(bigBytes);
    picture.box = {0, 0, 480, 2000};

    const auto [picMs, picOut] = measure(made({picture}));
    const auto [lineMs, lineOut] = measure(made({line}));
    const auto [fillMs, fillOut] = measure(made({filled}));
    const auto [bothMs, bothOut] = measure(made({both}));
    const auto [gradMs, gradOut] = measure(made(gradients));

    // Heavy overlays must not block the main thread: refused immediately without painting
    EXPECT_FALSE(picOut.pixels);
    EXPECT_EQ(picOut.status, xoj::blocks::OverlayStatus::TOO_HEAVY);
    EXPECT_LT(picMs.count(), 20);
    EXPECT_FALSE(fillOut.pixels);
    EXPECT_EQ(fillOut.status, xoj::blocks::OverlayStatus::TOO_HEAVY);
    EXPECT_LT(fillMs.count(), 20);
    EXPECT_FALSE(bothOut.pixels);
    EXPECT_EQ(bothOut.status, xoj::blocks::OverlayStatus::TOO_HEAVY);
    EXPECT_LT(bothMs.count(), 20);
    EXPECT_FALSE(lineOut.pixels);
    EXPECT_EQ(lineOut.status, xoj::blocks::OverlayStatus::TOO_HEAVY);
    EXPECT_LT(lineMs.count(), 20);
    EXPECT_FALSE(gradOut.pixels);
    EXPECT_EQ(gradOut.status, xoj::blocks::OverlayStatus::TOO_HEAVY);
    EXPECT_LT(gradMs.count(), 20);
}

}  // namespace
