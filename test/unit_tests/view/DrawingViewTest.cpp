/*
 * Xournal++
 *
 * A Drawing is a picture as data: what it refuses, what it paints, where it paints, on the canvas, in a PDF, on several
 * threads and as the preview of a gesture
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>
#include <pango/pangocairo.h>
#include <poppler.h>
#ifdef ENABLE_QPDF
#include <qpdf/Pl_Buffer.hh>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#endif
#include <zlib.h>

#include "model/Drawing.h"
#include "model/OverlayBase.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "util/raii/GObjectSPtr.h"
#include "view/DrawingView.h"
#include "view/Repaintable.h"
#include "view/View.h"
#include "view/overlays/DrawingOverlayView.h"

namespace {

constexpr Color RED{255, 0, 0};
constexpr Color GREEN{0, 255, 0};
constexpr Color BLUE{0, 0, 255};
constexpr Color BLACK{0, 0, 0};
constexpr Color HALF_RED{255, 0, 0, 128};
constexpr double NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();
constexpr double INF = std::numeric_limits<double>::infinity();

using Items = std::vector<DrawingItem>;

auto path(std::vector<PathStep> steps, std::optional<Color> stroke, std::optional<Color> fill = {}, double width = 1) {
    DrawingItem item;
    item.type = DrawingItem::Type::Path;
    item.path = std::move(steps);
    item.stroke = stroke;
    item.fill = fill;
    item.width = width;
    return item;
}
auto rect(double x, double y, double w, double h, std::optional<Color> stroke, std::optional<Color> fill = {},
          double width = 1) {
    return path({PathStep::move(x, y), PathStep::line(x + w, y), PathStep::line(x + w, y + h), PathStep::line(x, y + h),
                 PathStep::close()},
                stroke, fill, width);
}
auto ellipse(double x, double y, double w, double h, std::optional<Color> stroke, std::optional<Color> fill = {},
             double width = 1) {
    DrawingItem item;
    item.type = DrawingItem::Type::Ellipse;
    item.box = {x, y, w, h};
    item.stroke = stroke;
    item.fill = fill;
    item.width = width;
    return item;
}
auto words(std::string text, double x, double y, double size, double wrap = 0, const char* family = "Sans") {
    DrawingItem item;
    item.type = DrawingItem::Type::Text;
    item.text = std::move(text);
    item.box = {x, y, wrap, 0};
    item.font = XojFont(family, size);
    item.fill = BLACK;
    return item;
}
auto picture(std::shared_ptr<const std::string> bytes, double x, double y, double w, double h) {
    DrawingItem item;
    item.type = DrawingItem::Type::Image;
    item.image = std::move(bytes);
    item.box = {x, y, w, h};
    return item;
}

std::shared_ptr<const Drawing> made(Items items, const Drawing::Limits& limits = Drawing::PREVIEW_LIMITS) {
    Drawing::Problem problem;
    auto drawing = Drawing::make(std::move(items), problem, limits);
    EXPECT_TRUE(drawing) << problem.what;
    return drawing;
}

/// A PNG of `w` x `h` pixels: red left, blue right
std::shared_ptr<const std::string> png(int w, int h) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), 1, 0, 0);
    cairo_paint(cr.get());
    cairo_set_source_rgb(cr.get(), 0, 0, 1);
    cairo_rectangle(cr.get(), w / 2, 0, w - w / 2, h);
    cairo_fill(cr.get());
    auto bytes = std::make_shared<std::string>();
    cairo_surface_write_to_png_stream(
            surface.get(),
            [](void* out, const unsigned char* data, unsigned int length) {
                static_cast<std::string*>(out)->append(reinterpret_cast<const char*>(data), length);
                return CAIRO_STATUS_SUCCESS;
            },
            bytes.get());
    return bytes;
}

/// The start of a PNG which says it has `w` x `h` pixels: the header, and the start of the pixels
std::shared_ptr<const std::string> pngStart(uint32_t w, uint32_t h) {
    const auto be = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    const auto chunk = [&](const std::string& typeAndData) {
        const auto crc = static_cast<uint32_t>(
                crc32(0, reinterpret_cast<const Bytef*>(typeAndData.data()), static_cast<uInt>(typeAndData.size())));
        return be(static_cast<uint32_t>(typeAndData.size() - 4)) + typeAndData + be(crc);
    };
    return std::make_shared<std::string>("\x89PNG\r\n\x1a\n" +
                                         chunk("IHDR" + be(w) + be(h) + std::string{8, 6, 0, 0, 0}) +
                                         chunk("IDAT" + std::string{0x78, 0x01, 0x00}));
}

/// A page from `origin` of `size` points, painted at `zoom` on a display with `dpi` device pixels per unit
struct Canvas {
    Canvas(double size, double zoom = 1, int dpi = 1, double origin = 0):
            zoom(zoom),
            dpi(dpi),
            origin(origin),
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(std::ceil(size * zoom * dpi)),
                                               static_cast<int>(std::ceil(size * zoom * dpi))),
                    xoj::util::adopt) {
        cairo_surface_set_device_scale(surface.get(), dpi, dpi);
        cr = xoj::util::CairoSPtr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_scale(cr.get(), zoom, zoom);
        cairo_translate(cr.get(), -origin, -origin);
    }
    void draw(const Drawing& d) {
        xoj::view::drawDrawing(d, xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY, dpi));
        EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
    }
    int width() const { return cairo_image_surface_get_width(surface.get()); }
    int height() const { return cairo_image_surface_get_height(surface.get()); }
    uint32_t pixel(int x, int y) const {
        cairo_surface_flush(surface.get());
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + y * cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(row)[x];
    }
    /// The pixel at a point of the page
    uint32_t at(double x, double y) const {
        return pixel(static_cast<int>((x - origin) * zoom * dpi), static_cast<int>((y - origin) * zoom * dpi));
    }
    std::vector<uint32_t> pixels() const {
        std::vector<uint32_t> result;
        for (int y = 0; y < height(); ++y) {
            for (int x = 0; x < width(); ++x) {
                result.push_back(pixel(x, y));
            }
        }
        return result;
    }

    double zoom;
    int dpi;
    double origin;
    xoj::util::CairoSurfaceSPtr surface;
    xoj::util::CairoSPtr cr;
};

bool refused(Items items, const std::string& expected = {}) {
    Drawing::Problem problem;
    const auto drawing = Drawing::make(std::move(items), problem);
    EXPECT_FALSE(drawing);
    EXPECT_FALSE(problem.what.empty());
    EXPECT_NE(problem.what.find(expected), std::string::npos) << problem.what;
    return !drawing;
}

struct ZoomCase {
    double zoom;
    int dpi;
};
constexpr ZoomCase ZOOMS[] = {{1, 1}, {2, 1}, {1, 2}, {2, 2}};

}  // namespace

TEST(Drawing, refusesNumbersWhichHaveNoPlace) {
    for (const double bad: {NOT_A_NUMBER, INF, -INF, 1e5 + 1, 1e300}) {
        refused({path({PathStep::move(bad, 0)}, RED)});
        refused({path({PathStep::move(0, 0), PathStep::line(0, bad)}, RED)});
        refused({path({PathStep::move(0, 0), PathStep::curve({bad, 0}, {0, 0}, 1, 1)}, RED)});
        refused({path({PathStep::move(0, 0), PathStep::curve({0, 0}, {0, bad}, 1, 1)}, RED)});
        refused({ellipse(bad, 0, 1, 1, RED)});
        refused({ellipse(0, 0, bad, 1, RED)});
        refused({words("a", 0, bad, 10)});
        refused({words("a", 0, 0, 10, bad)});
        refused({picture(png(2, 2), 0, 0, 1, bad)});
    }
    refused({ellipse(1e5, 0, 1e5, 1, RED)}, "box");
    refused({ellipse(0, 0, -1, 1, RED)}, "negative");
    refused({rect(0, 0, 1, 1, RED, {}, 0)}, "width");
    refused({rect(0, 0, 1, 1, RED, {}, -1)}, "width");
    refused({rect(0, 0, 1, 1, RED, {}, NOT_A_NUMBER)}, "width");
    refused({rect(0, 0, 1, 1, RED, {}, 1001)}, "width");
    refused({words("a", 0, 0, 0)}, "font size");
    refused({words("a", 0, 0, 1001)}, "font size");
    refused({words("a", 0, 0, NOT_A_NUMBER)}, "font size");
    refused({words("a", 0, 0, 1e12)}, "font size");
    // Without a stroke, the width of a path does not matter
    EXPECT_TRUE(made({rect(0, 0, 1, 1, {}, RED, NOT_A_NUMBER)}));
}

TEST(Drawing, refusesBadTextAndPaths) {
    refused({words("\xff\xfe", 0, 0, 10)}, "UTF-8");
    refused({words(std::string("a\0b", 3), 0, 0, 10)}, "UTF-8");
    refused({words("a", 0, 0, 10, 0, "\xc3")}, "UTF-8");
    refused({words("a", 0, 0, 10, 0, "")}, "font");
    refused({words("a", 0, 0, 10, 0, std::string(201, 'x').c_str())}, "font");
    auto outlined = words("a", 0, 0, 10);
    outlined.stroke = RED;
    refused({outlined}, "stroke");
    auto invisible = words("a", 0, 0, 10);
    invisible.fill.reset();
    refused({invisible}, "fill");
    auto framed = picture(png(2, 2), 0, 0, 1, 1);
    framed.stroke = RED;
    refused({framed}, "stroke");
    refused({path({PathStep::line(1, 1)}, RED)}, "move");
    refused({path({PathStep::close()}, RED)}, "move");
    // Glyphs far beyond the place limit
    refused({words(std::string(200, 'W'), 0, 0, 1000)}, "too large");
    refused({words(std::string(200, '\n'), 0, 0, 1000)}, "too large");
}

TEST(Drawing, saysWhichItemIsWrong) {
    Drawing::Problem problem;
    Drawing::make({rect(0, 0, 1, 1, RED), ellipse(0, 0, -1, 1, RED)}, problem);
    EXPECT_EQ(problem.item, std::optional<size_t>(1));
    EXPECT_TRUE(Drawing::make({}, problem));
    EXPECT_TRUE(problem.what.empty());
}

TEST(Drawing, refusesMoreThanItsLimits) {
    const auto dot = ellipse(0, 0, 1, 1, RED);  // no path steps
    Drawing::Problem problem;
    EXPECT_FALSE(Drawing::make(Items(1001, dot), problem)) << "without a word, the limits of a preview";
    for (const auto limits: {Drawing::PREVIEW_LIMITS, Drawing::AREA_LIMITS}) {
        SCOPED_TRACE(limits.items);
        EXPECT_TRUE(made(Items(limits.items, dot), limits));
        EXPECT_FALSE(Drawing::make(Items(limits.items + 1, dot), problem, limits));
        EXPECT_NE(problem.what.find("at most " + std::to_string(limits.items) + " items"), std::string::npos);

        std::vector<PathStep> steps{PathStep::move(0, 0)};
        steps.resize(limits.steps, PathStep::line(1, 1));
        EXPECT_TRUE(made({path(steps, RED)}, limits));
        EXPECT_FALSE(Drawing::make({path(steps, RED), path({PathStep::move(0, 0)}, RED)}, problem, limits));
        EXPECT_NE(problem.what.find("at most " + std::to_string(limits.steps) + " steps"), std::string::npos);
    }

    const std::string half(Drawing::MAX_TEXT_BYTES / 2, 'a');
    EXPECT_TRUE(made({words(half, 0, 0, 1, 100), words(half, 0, 0, 1, 100)}));
    refused({words(half, 0, 0, 1, 100), words(half + "a", 0, 0, 1, 100)}, "bytes");
}

TEST(Drawing, refusesPicturesItCannotRead) {
    refused({picture(nullptr, 0, 0, 1, 1)}, "picture");
    refused({picture(std::make_shared<const std::string>(), 0, 0, 1, 1)}, "picture");
    refused({picture(std::make_shared<const std::string>("not a picture"), 0, 0, 1, 1)}, "PNG and JPEG");
    refused({picture(std::make_shared<const std::string>("<svg xmlns='http://www.w3.org/2000/svg'/>"), 0, 0, 1, 1)},
            "PNG and JPEG");
    const auto whole = png(64, 64);
    refused({picture(std::make_shared<const std::string>(whole->substr(0, 40)), 0, 0, 1, 1)}, "cannot be read");
    // 100 000 x 100 000 pixels in a file of 50 bytes: nothing is unpacked
    refused({picture(pngStart(100000, 100000), 0, 0, 1, 1)}, "megapixels");
    refused({picture(pngStart(5000, 5000), 0, 0, 1, 1)}, "megapixels");
    // All pictures together count, but the same bytes are unpacked once
    const auto big = png(3000, 3000);
    const auto holder = made({picture(big, 0, 0, 1, 1), picture(big, 2, 2, 1, 1)});
    ASSERT_TRUE(holder);
    EXPECT_EQ(made({picture(big, 0, 0, 1, 1)})->imageOf(0), holder->imageOf(0)) << "unpacked once";
    refused({picture(big, 0, 0, 1, 1), picture(png(2900, 2900), 2, 2, 1, 1)}, "megapixels");
    // Also when the second one is unpacked already
    const auto other = png(2900, 2900);
    const auto holdsOther = made({picture(other, 0, 0, 1, 1)});
    refused({picture(big, 0, 0, 1, 1), picture(other, 2, 2, 1, 1)}, "megapixels");
    refused({picture(std::make_shared<const std::string>("\x89PNG\r\n\x1a\n" + std::string(17 << 20, 'x')), 0, 0, 1,
                     1)},
            "16 MiB");
}

TEST(Drawing, paintsWhatIsInTheList) {
    const auto d = made({rect(10, 10, 40, 40, {}, RED), rect(30, 30, 40, 40, {}, GREEN),
                         ellipse(100, 10, 40, 40, BLUE, RED, 8),
                         path({PathStep::move(10, 100), PathStep::line(90, 100), PathStep::line(90, 150)}, {}, BLUE),
                         rect(100, 100, 40, 40, {}, HALF_RED), picture(png(2, 2), 150, 150, 40, 40)});
    for (const auto& [zoom, dpi]: ZOOMS) {
        SCOPED_TRACE(testing::Message() << "zoom " << zoom << " dpi " << dpi);
        Canvas c(200, zoom, dpi);
        c.draw(*d);
        EXPECT_EQ(c.at(20, 20), 0xffff0000U);
        EXPECT_EQ(c.at(40, 40), 0xff00ff00U) << "later items are on top";
        EXPECT_EQ(c.at(120, 30), 0xffff0000U) << "inside the ellipse";
        EXPECT_EQ(c.at(120, 10), 0xff0000ffU) << "its outline, above the fill";
        EXPECT_EQ(c.at(98, 30), 0xff0000ffU) << "the outline is centred on the line";
        EXPECT_EQ(c.at(94, 30), 0U) << "half the line width and no more";
        EXPECT_EQ(c.at(70, 120), 0xff0000ffU) << "an open path is filled as if closed";
        EXPECT_EQ(c.at(20, 120), 0U);
        EXPECT_EQ(c.at(120, 120), 0x80800000U);
        EXPECT_EQ(c.at(151, 170), 0xffff0000U) << "the picture reaches its box";
        EXPECT_EQ(c.at(188, 170), 0xff0000ffU);
        EXPECT_EQ(c.at(148, 170), 0U) << "and not beyond it";
        EXPECT_EQ(c.at(192, 170), 0U);
        EXPECT_EQ(c.at(170, 148), 0U);
        EXPECT_EQ(c.at(170, 192), 0U);
    }
}

TEST(Drawing, roundCapsAndJoinsAndNoDashes) {
    const auto d = made({path({PathStep::move(50, 50), PathStep::line(100, 50)}, RED, {}, 20)});
    Canvas c(200);
    c.draw(*d);
    EXPECT_EQ(c.at(41, 50), 0xffff0000U) << "a round cap reaches half the width beyond the end";
    EXPECT_EQ(c.at(41, 41), 0U) << "but not into the corner";
}

TEST(Drawing, wrapsAndPlacesText) {
    const auto one = made({words("one two three four five six", 20, 30, 20)});
    const auto wrapped = made({words("one two three four five six", 20, 30, 20, 80)});
    EXPECT_NEAR(one->bounds().minY, 29, 6);
    EXPECT_NEAR(one->bounds().minX, 19, 4);
    EXPECT_LT(wrapped->bounds().maxX, 20 + 80 + 4);
    EXPECT_GT(wrapped->bounds().getHeight(), 2.5 * one->bounds().getHeight());
    const auto lines = made({words("a\nb\nc", 20, 30, 20)});
    EXPECT_GT(lines->bounds().getHeight(), 2.5 * one->bounds().getHeight() / 1.2);
}

TEST(Drawing, anEmptyOrInvisibleThingHasNoBounds) {
    EXPECT_FALSE(made({})->bounds().isValid());
    EXPECT_FALSE(made({ellipse(5, 5, 0, 10, RED), picture(png(2, 2), 5, 5, 10, 0), path({}, RED),
                       rect(0, 0, 5, 5, {}, {}), rect(0, 0, 5, 5, Color{1, 2, 3, 0}), words("", 0, 0, 10)})
                         ->bounds()
                         .isValid());
    EXPECT_FALSE(made({})->repaintBounds(1).isValid());
    Canvas c(100);
    c.draw(*made({ellipse(5, 5, 0, 10, RED), ellipse(5, 5, 1e-300, 1e-300, RED), picture(png(2, 2), 5, 5, 10, 0)}));
    EXPECT_EQ(c.pixels(), std::vector<uint32_t>(c.pixels().size(), 0));
}

TEST(Drawing, boundsContainCapsJoinsAndCurves) {
    const auto d = made({path({PathStep::move(50, 50), PathStep::curve({50, 0}, {100, 0}, 100, 50)}, RED, {}, 10)});
    EXPECT_DOUBLE_EQ(d->bounds().minX, 45);
    EXPECT_DOUBLE_EQ(d->bounds().maxX, 105);
    EXPECT_DOUBLE_EQ(d->bounds().maxY, 55);
    EXPECT_LE(d->bounds().minY, 12.5);
    EXPECT_GT(d->repaintBounds(0.5).maxX, d->repaintBounds(4).maxX) << "a pixel is bigger when zoomed out";
}

/// Paints random lists and looks for pixels outside the bounds. XOPP_DRAWING_SEEDS sets how many
TEST(Drawing, nothingIsPaintedOutsideTheBounds) {
    const char* seeds = std::getenv("XOPP_DRAWING_SEEDS");
    const unsigned count = seeds ? static_cast<unsigned>(std::atoi(seeds)) : 150;
    const auto photo = png(5, 3);
    for (unsigned seed = 0; seed < count; ++seed) {
        std::mt19937 rng(seed);
        const auto number = [&](double from, double to) {
            return std::uniform_real_distribution<double>(from, to)(rng);
        };
        const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
        const auto colour = [&]() -> std::optional<Color> {
            if (pick(4) == 0) {
                return std::nullopt;
            }
            return Color{uint8_t(pick(256)), uint8_t(pick(256)), uint8_t(pick(256)), uint8_t(pick(3) ? 255 : 90)};
        };
        const auto point = [&] { return xoj::util::Point<double>(number(0, 100), number(0, 100)); };
        const auto width = [&] { return pick(3) ? number(0.1, 4) : number(4, 40); };

        Items items;
        for (int i = pick(4) + 1; i > 0; --i) {
            switch (pick(4)) {
                case 0: {
                    std::vector<PathStep> steps{PathStep::move(point().x, point().y)};
                    for (int s = pick(8); s > 0; --s) {
                        const auto p = point();
                        switch (pick(5)) {
                            case 0:
                                steps.push_back(PathStep::move(p.x, p.y));
                                break;
                            case 1:
                                steps.push_back(PathStep::curve(point(), point(), p.x, p.y));
                                break;
                            case 2:
                                steps.push_back(PathStep::close());
                                break;
                            default:
                                steps.push_back(PathStep::line(p.x, p.y));
                        }
                    }
                    items.push_back(path(std::move(steps), colour(), colour(), width()));
                    break;
                }
                case 1:
                    items.push_back(
                            ellipse(point().x, point().y, number(0, 60), number(0, 60), colour(), colour(), width()));
                    break;
                case 2: {
                    static const char* const WORDS[] = {"fjord",     "Äpfel\nAV", "WWW",       "j",
                                                        "g fly off", "ที่นี่",        "italic ff", "  padded  "};
                    static const char* const FONTS[] = {"Sans", "Excalifont", "Serif Bold Italic", "Monospace Italic"};
                    items.push_back(words(WORDS[pick(8)], point().x, point().y,
                                          pick(3) ? number(4, 20) : number(0.1, 3), pick(3) ? 0 : number(1, 60),
                                          FONTS[pick(4)]));
                    break;
                }
                default:
                    items.push_back(picture(photo, point().x, point().y, number(0, 60), number(0, 60)));
            }
        }
        const auto d = made(std::move(items));
        ASSERT_TRUE(d);
        const double zoom = std::vector<double>{0.3, 1, 2, 4.7}[static_cast<size_t>(pick(4))];
        const int dpi = 1 + pick(2);
        Canvas c(400, zoom, dpi, -150);
        c.draw(*d);
        const Range bounds = d->repaintBounds(zoom);
        const double step = 1.0 / (zoom * dpi);
        size_t outside = 0;
        Range seen;
        for (int y = 0; y < c.height(); ++y) {
            for (int x = 0; x < c.width(); ++x) {
                if (c.pixel(x, y) == 0) {
                    continue;
                }
                const double px = x * step + c.origin;
                const double py = y * step + c.origin;
                if (!bounds.isValid() || px < bounds.minX || py < bounds.minY || px + step > bounds.maxX ||
                    py + step > bounds.maxY) {
                    ++outside;
                    seen.addPoint(px, py);
                }
            }
        }
        ASSERT_EQ(outside, 0U) << "seed " << seed << " zoom " << zoom << " dpi " << dpi << ": painted from "
                               << seen.minX << "," << seen.minY << " to " << seen.maxX << "," << seen.maxY
                               << ", bounds " << bounds.minX << "," << bounds.minY << " to " << bounds.maxX << ","
                               << bounds.maxY;
    }
}

TEST(Drawing, severalThreadsPaintOneDrawing) {
    const auto d = made({rect(5, 5, 90, 90, BLUE, HALF_RED, 3), words("shared words", 10, 20, 14, 60, "Excalifont"),
                         picture(png(32, 32), 10, 50, 40, 40), ellipse(20, 20, 50, 30, GREEN)});
    Canvas expected(100, 2);
    expected.draw(*d);
    const auto reference = expected.pixels();

    std::vector<std::thread> threads;
    std::vector<int> differences(4, 0);
    for (size_t t = 0; t < differences.size(); ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 100; ++i) {
                Canvas c(100, 2);
                xoj::view::drawDrawing(*d, xoj::view::Context::createDefault(c.cr.get(), CAIRO_OPERATOR_MULTIPLY));
                differences[t] += c.pixels() != reference;
            }
        });
    }
    for (auto& t: threads) {
        t.join();
    }
    EXPECT_EQ(differences, std::vector<int>(4, 0));
}

TEST(Drawing, staysTextAndLinesInAPdf) {
    const auto photo = png(8, 8);
    const auto d = made(
            {path({PathStep::move(10, 10), PathStep::line(100, 10), PathStep::curve({120, 10}, {120, 40}, 100, 40)},
                  RED, {}, 2),
             words("kept as words", 10, 60, 14), picture(photo, 10, 100, 40, 40), picture(photo, 60, 100, 40, 40)});
    std::string pdf;
    {
        auto gone = made(d->items());
        xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create_for_stream(
                                                    [](void* out, const unsigned char* data, unsigned int length) {
                                                        static_cast<std::string*>(out)->append(
                                                                reinterpret_cast<const char*>(data), length);
                                                        return CAIRO_STATUS_SUCCESS;
                                                    },
                                                    &pdf, 200, 200),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        xoj::view::drawDrawing(*gone, xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY));
        ASSERT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
        gone.reset();  // before the file is written, which holds the picture
        cairo_show_page(cr.get());
    }

    GError* error = nullptr;
    GBytes* bytes = g_bytes_new(pdf.data(), pdf.size());
    xoj::util::GObjectSPtr<PopplerDocument> doc(poppler_document_new_from_bytes(bytes, nullptr, &error),
                                                xoj::util::adopt);
    g_bytes_unref(bytes);
    ASSERT_TRUE(doc) << error->message;
    xoj::util::GObjectSPtr<PopplerPage> page(poppler_document_get_page(doc.get(), 0), xoj::util::adopt);
    char* text = poppler_page_get_text(page.get());
    EXPECT_NE(std::string(text).find("kept as words"), std::string::npos) << text;
    g_free(text);

#ifdef ENABLE_QPDF
    QPDF q;
    q.processMemoryFile("drawing", pdf.data(), pdf.size());
    auto first = QPDFPageDocumentHelper(q).getAllPages().front();
    Pl_Buffer contents("contents");
    first.pipeContents(&contents);
    contents.finish();
    const auto stream = contents.getString();
    EXPECT_NE(stream.find(" l\n"), std::string::npos) << "a line is a line:\n" << stream;
    EXPECT_NE(stream.find(" c\n"), std::string::npos) << "a curve is a curve";
    EXPECT_EQ(first.getImages().size(), 1U) << "the same picture is held once";
#endif
}

namespace {

/// A screen which paints only what it is told: what is left over shows that something was not told
/// The part of the pixels of which a channel differs by more than a quarter
double differing(const Canvas& a, const Canvas& b) {
    const auto first = a.pixels();
    const auto second = b.pixels();
    size_t differ = 0;
    for (size_t i = 0; i < first.size(); ++i) {
        for (int shift: {0, 8, 16, 24}) {
            if (std::abs(static_cast<int>(first[i] >> shift & 0xff) - static_cast<int>(second[i] >> shift & 0xff)) >
                64) {
                ++differ;
                break;
            }
        }
    }
    return static_cast<double>(differ) / static_cast<double>(first.size());
}

/// As a drawing without thinning and pieces paints it: one stroke of all the points
void strokeAtOnce(cairo_t* cr, const std::vector<PathStep>& steps, double width) {
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_set_line_width(cr, width);
    for (const auto& step: steps) {
        if (step.type == PathStep::Type::Move) {
            cairo_move_to(cr, step.to.x, step.to.y);
        } else if (step.type == PathStep::Type::Close) {
            cairo_close_path(cr);
        } else {
            cairo_line_to(cr, step.to.x, step.to.y);
        }
    }
    cairo_stroke(cr);
}

/// Points from left to right over `size`: a random walk, or noise
std::vector<PathStep> plot(size_t n, double size, bool noise) {
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> anywhere(0.1 * size, 0.9 * size);
    std::uniform_real_distribution<double> by(-size / 100, size / 100);
    std::vector<PathStep> steps;
    double y = size / 2;
    for (size_t i = 0; i < n; ++i) {
        const double x = size * static_cast<double>(i) / static_cast<double>(n);
        y = noise ? anywhere(rng) : std::clamp(y + by(rng), 0.1 * size, 0.9 * size);
        steps.push_back(i == 0 ? PathStep::move(x, y) : PathStep::line(x, y));
    }
    return steps;
}

/// Cairo keeps an error of its context: nothing would be painted after letters which are too large for it
TEST(Drawing, lettersTooLargeForCairoDoNotStopWhatFollows) {
    const auto d = made({words("W", 0, 0, 1000), rect(0, 0, 1, 1, {}, RED)});
    // Letters of 200000 pixels: a picture cannot be that large, so only the context is
    Canvas canvas(200);
    cairo_scale(canvas.cr.get(), 200, 200);
    canvas.draw(*d);
    EXPECT_EQ(cairo_status(canvas.cr.get()), CAIRO_STATUS_SUCCESS);
    EXPECT_EQ(canvas.at(100, 100), 0xffff0000U) << "the item after the letters";
}

TEST(Drawing, longLinesAreThinnedAndStrokedInPiecesAndLookTheSame) {
    for (const bool noise: {false, true}) {
        for (const size_t n: {size_t{150}, size_t{1500}, size_t{10000}}) {
            for (const auto [zoom, dpi]: ZOOMS) {
                // Below a pixel, a point which is left out takes its ink with it
                for (const double width: {0.2, 0.5, 1.0, 3.0}) {
                    SCOPED_TRACE((noise ? "noise " : "walk ") + std::to_string(n) + " zoom " + std::to_string(zoom) +
                                 " dpi " + std::to_string(dpi) + " width " + std::to_string(width));
                    const auto steps = plot(n, 200, noise);
                    Canvas expected(200, zoom, dpi);
                    strokeAtOnce(expected.cr.get(), steps, width);
                    Canvas got(200, zoom, dpi);
                    got.draw(*made({path(steps, RED, {}, width)}, Drawing::AREA_LIMITS));
                    EXPECT_LE(differing(expected, got), 0.01);
                }
            }
        }
    }
}

/// A closed line which is longer than a piece closes to its start, not to that of the last piece
TEST(Drawing, aLongClosedLineClosesAtItsStart) {
    std::vector<PathStep> steps{PathStep::move(10, 10)};
    for (int i = 1; i <= 150; ++i) {
        steps.push_back(PathStep::line(10 + i, 10));
    }
    steps.push_back(PathStep::line(160, 160));
    steps.push_back(PathStep::close());
    Canvas expected(200);
    strokeAtOnce(expected.cr.get(), steps, 4);
    Canvas got(200);
    got.draw(*made({path(steps, RED, {}, 4)}));
    EXPECT_EQ(got.at(85, 85), 0xffff0000U);
    EXPECT_LE(differing(expected, got), 0.001);
}

TEST(Drawing, aGradientFillsAlongItsLine) {
    auto item = rect(0, 0, 100, 100, {});
    auto gradient = std::make_shared<DrawingGradient>();
    gradient->to = {100, 0};
    gradient->stops = {{0, RED}, {1, BLUE}};
    item.gradient = gradient;
    Canvas canvas(100);
    canvas.draw(*made({item}));
    EXPECT_GT(canvas.at(2, 50) >> 16 & 0xff, 240U);
    EXPECT_GT(canvas.at(97, 50) & 0xff, 240U);
    EXPECT_NEAR(canvas.at(50, 50) >> 16 & 0xff, 127, 3);

    auto round = std::make_shared<DrawingGradient>(*gradient);
    round->radial = true;
    round->from = {50, 50};
    round->radius = 40;
    item.gradient = round;
    Canvas radial(100);
    radial.draw(*made({item}));
    EXPECT_GT(radial.at(50, 50) >> 16 & 0xff, 240U);
    EXPECT_GT(radial.at(2, 2) & 0xff, 240U);
}

TEST(Drawing, aGroupIsMovedAndClippedAndNoMore) {
    auto place = std::make_shared<DrawingPlace>();
    cairo_matrix_translate(&place->matrix, 50, 20);
    cairo_matrix_scale(&place->matrix, 2, 2);
    place->clips.push_back({place->matrix, {0, 0, 10, 10}});
    auto inside = rect(0, 0, 40, 40, {}, RED);
    inside.place = place;
    const auto outside = rect(0, 0, 10, 10, {}, BLUE);
    Canvas canvas(100);
    canvas.draw(*made({inside, inside, outside, inside}));
    EXPECT_EQ(canvas.at(55, 25), 0xffff0000U);
    EXPECT_EQ(canvas.at(75, 25), 0U) << "clipped";
    EXPECT_EQ(canvas.at(5, 5), 0xff0000ffU) << "what follows is not in the group";
}

TEST(Drawing, textLinesPreserveTextAndSupportPerPieceStyle) {
    const auto d = made({words("Ask before the exam: only page 12", 10, 10, 12, 140)});
    ASSERT_TRUE(d);
    ASSERT_EQ(d->items().size(), 1U);
    const auto& lines = d->items()[0].lines;
    ASSERT_GE(lines.size(), 2U);
    std::string joined;
    for (const auto& l: lines) {
        joined += l.text;
    }
    EXPECT_EQ(joined, "Ask before the exam: only page 12");

    // Pre-broken pieces on the same baseline with per-piece font and fill
    DrawingItem rich;
    rich.type = DrawingItem::Type::Text;
    rich.font = XojFont("Sans", 12);
    rich.fill = BLACK;
    rich.lines = {
            {"Red ", 10, 30, 25, false, std::nullopt, RED},
            {"Blue", 40, 30, 30, false, XojFont("Serif", 14), BLUE},
    };
    const auto richDrawing = made({rich});
    ASSERT_TRUE(richDrawing);
    EXPECT_EQ(richDrawing->items()[0].text, "Red Blue");
    Canvas c(120, 2);
    c.draw(*richDrawing);
    bool sawRed = false;
    bool sawBlue = false;
    for (const uint32_t px: c.pixels()) {
        const uint8_t r = static_cast<uint8_t>((px >> 16) & 0xffU);
        const uint8_t g = static_cast<uint8_t>((px >> 8) & 0xffU);
        const uint8_t b = static_cast<uint8_t>(px & 0xffU);
        if (r > 120 && b < 20 && g < 20) {
            sawRed = true;
        }
        if (b > 120 && r < 20 && g < 20) {
            sawBlue = true;
        }
    }
    EXPECT_TRUE(sawRed);
    EXPECT_TRUE(sawBlue);
}

TEST(Drawing, validatesItemIdAndElementLimits) {
    auto badId = rect(0, 0, 10, 10, RED);
    badId.id = std::string(Drawing::MAX_ID_BYTES + 1, 'a');
    refused({badId}, "id");

    badId.id = "\xff";
    refused({badId}, "id");

    Drawing::Problem problem;
    EXPECT_FALSE(Drawing::make({words(std::string(2001, '\n'), 0, 0, 1)}, problem, Drawing::ELEMENT_LIMITS));
    EXPECT_NE(problem.what.find("2000 lines"), std::string::npos);
}

TEST(Drawing, brokenLinePaintingMatchesWholeLayoutForExistingPreviews) {
    // Compare Drawing's broken-line rendering against painting a whole PangoLayout directly (old behavior)
    struct Case {
        const char* name;
        const char* text;
        double wrap;
        double anchorX;
        double anchorY;
    };
    const Case cases[] = {
            {"wrapped English", "Ask before the exam: only page 12", 120, 0, 0},
            {"centered multiline", "WWWWWWWW\nW", 0, 0.5, 0},
            {"right-aligned", "hello   \nworld", 100, 1.0, 0},
            {"empty line", "a\n\nb", 0, 0, 0},
            {"padded", "  padded  ", 0, 0, 0},
            {"Thai", "ภาษาไทย ทดสอบสระ ที่นี่", 120, 0, 0},
            {"mixed BiDi", "Hello مرحبا world", 120, 0, 0},
    };
    for (const auto& c: cases) {
        SCOPED_TRACE(c.name);
        DrawingItem item = words(c.text, 100, 20, 12, c.wrap, "Sans");
        item.anchorX = c.anchorX;
        item.anchorY = c.anchorY;
        const auto d = made({item});
        ASSERT_TRUE(d);

        Canvas got(220, 2);
        got.draw(*d);

        // Paint whole PangoLayout directly as before
        Canvas expected(220, 2);
        auto ctx = Drawing::createTextContext();
        xoj::util::GObjectSPtr<PangoLayout> layout(pango_layout_new(ctx.get()), xoj::util::adopt);
        pango_layout_set_width(layout.get(), c.wrap > 0 ? static_cast<int>(std::lround(c.wrap * PANGO_SCALE)) : -1);
        pango_layout_set_alignment(layout.get(), c.anchorX == 0 ? PANGO_ALIGN_LEFT :
                                                 c.anchorX < 1  ? PANGO_ALIGN_CENTER :
                                                                  PANGO_ALIGN_RIGHT);
#if PANGO_VERSION_CHECK(1, 48, 5)
        pango_layout_set_line_spacing(layout.get(), 1.0);
#endif
        PangoFontDescription* desc = pango_font_description_from_string("Sans");
        pango_font_description_set_absolute_size(desc, 12 * PANGO_SCALE);
        pango_layout_set_font_description(layout.get(), desc);
        pango_font_description_free(desc);
        pango_layout_set_text(layout.get(), c.text, -1);

        PangoRectangle logical{};
        pango_layout_get_extents(layout.get(), nullptr, &logical);
        double bx = 100;
        double by = 20;
        if (c.anchorX > 0) {
            bx -= pango_units_to_double(logical.x) + c.anchorX * pango_units_to_double(logical.width);
        }
        by -= c.anchorY * pango_units_to_double(logical.height);
        cairo_set_source_rgb(expected.cr.get(), 0, 0, 0);
        cairo_translate(expected.cr.get(), bx, by);
        cairo_move_to(expected.cr.get(), 0, 0);
        pango_cairo_show_layout(expected.cr.get(), layout.get());

        EXPECT_EQ(got.pixels(), expected.pixels());
    }
}

class Screen: public xoj::view::Repaintable {
public:
    Range getVisiblePart() const override { return Range(0, 0, 200, 200); }
    double getZoom() const override { return zoom; }
    ZoomControl* getZoomControl() const override { return nullptr; }
    double getWidth() const override { return 200; }
    double getHeight() const override { return 200; }
    xoj::util::Point<double> toWidgetCoordinates(const xoj::util::Point<double>& p) const override { return p; }
    xoj::util::Rectangle<double> toWidgetCoordinates(const xoj::util::Rectangle<double>& r) const override { return r; }
    void flagDirtyRegion(const Range& rg) const override { dirty.push_back(rg); }
    void drawAndDeleteToolView(xoj::view::ToolView*, const Range&) override { ADD_FAILURE(); }
    void deleteOverlayView(xoj::view::OverlayView* v, Range rg) override {
        EXPECT_EQ(v, view.get());
        view.reset();
        dirty.push_back(rg);
    }
    cairo_operator_t getHighlighterOperator() const override { return CAIRO_OPERATOR_MULTIPLY; }

    /// Paints the dirty places again, as the canvas does
    void refresh() {
        for (const Range& rg: dirty) {
            xoj::util::CairoSaveGuard guard(canvas.cr.get());
            cairo_rectangle(canvas.cr.get(), rg.minX, rg.minY, rg.getWidth(), rg.getHeight());
            cairo_clip(canvas.cr.get());
            cairo_set_operator(canvas.cr.get(), CAIRO_OPERATOR_CLEAR);
            cairo_paint(canvas.cr.get());
            cairo_set_operator(canvas.cr.get(), CAIRO_OPERATOR_OVER);
            if (view) {
                view->draw(canvas.cr.get());
            }
        }
        dirty.clear();
    }

    /// What the screen would look like if it was painted as a whole
    std::vector<uint32_t> fresh() {
        Canvas c(200, zoom);
        if (view) {
            view->draw(c.cr.get());
        }
        return c.pixels();
    }

    double zoom = 1;
    Canvas canvas{200, 1};
    std::unique_ptr<xoj::view::OverlayView> view;
    mutable std::vector<Range> dirty;
};

class Gesture: public OverlayBase {};

}  // namespace

TEST(DrawingPreview, leavesNoTracesWhenTheDrawingMovesShrinksOrGoes) {
    Screen screen;
    Gesture gesture;
    auto preview = std::make_unique<xoj::view::DrawingPreview>();
    const auto shape = [](double x, double size) {
        return made({rect(x, x, size, size, RED, BLUE, 7), words("tag", x, x + size + 2, 9)});
    };
    preview->show(shape(10, 60));  // at the press, before there is a view
    screen.view = preview->createView(gesture, &screen);
    ASSERT_TRUE(screen.view->isViewOf(&gesture));
    screen.refresh();
    EXPECT_EQ(screen.canvas.pixels(), screen.fresh());
    EXPECT_NE(screen.canvas.at(40, 40), 0U);
    EXPECT_TRUE(screen.view->getOverlayBounds().contains(xoj::util::Rectangle<double>(10, 10, 60, 70)));

    for (const auto& next:
         {shape(100, 60), shape(110, 20), made({}), shape(5, 190), std::shared_ptr<const Drawing>()}) {
        preview->show(next);
        screen.refresh();
        EXPECT_EQ(screen.canvas.pixels(), screen.fresh());
        const bool drawsSomething = next && !next->items().empty();
        EXPECT_EQ(screen.view->getOverlayBounds().isValid(), drawsSomething);
    }

    preview->show(shape(50, 50));
    screen.refresh();
    preview.reset();  // the gesture ends
    screen.refresh();
    EXPECT_FALSE(screen.view);
    EXPECT_EQ(screen.canvas.pixels(), screen.fresh());
    EXPECT_EQ(screen.canvas.at(60, 60), 0U);
}

/**
 * 60 replacements a second of 200 items at zoom 2 on an A4 page: the list is made, shown and painted each time. Run by
 * hand (--gtest_also_run_disabled_tests), in a build without assertions; it prints the times.
 */
TEST(DrawingSpeed, DISABLED_replacingTwoHundredItems) {
    const auto photo = png(64, 64);
    const auto items = [&](int shift) {
        Items list;
        for (int i = 0; i < 200; ++i) {
            const double x = 20 + (i % 10) * 55 + shift % 7;
            const double y = 20 + (i / 10) * 40;
            switch (i % 4) {
                case 0:
                    list.push_back(rect(x, y, 45, 30, BLACK, HALF_RED, 2));
                    break;
                case 1:
                    list.push_back(ellipse(x, y, 45, 30, BLUE, GREEN, 2));
                    break;
                case 2:
                    list.push_back(words("label " + std::to_string(i), x, y, 11));
                    break;
                default:
                    list.push_back(path(
                            {PathStep::move(x, y), PathStep::curve({x + 15, y + 30}, {x + 30, y - 10}, x + 45, y + 20)},
                            RED, {}, 3));
            }
        }
        list.back() = picture(photo, 500, 780, 60, 60);
        return list;
    };
    const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
    constexpr int ROUNDS = 120;
    double making = 0, painting = 0;
    Canvas c(842, 2);
    for (int i = 0; i < ROUNDS; ++i) {
        const auto start = std::chrono::steady_clock::now();
        const auto d = made(items(i));
        const auto built = std::chrono::steady_clock::now();
        cairo_set_operator(c.cr.get(), CAIRO_OPERATOR_CLEAR);
        cairo_paint(c.cr.get());
        xoj::view::drawDrawing(*d, xoj::view::Context::createDefault(c.cr.get(), CAIRO_OPERATOR_MULTIPLY));
        cairo_surface_flush(c.surface.get());
        making += ms(start, built);
        painting += ms(built, std::chrono::steady_clock::now());
    }
    std::printf("200 items at zoom 2: make %.2f ms, clear and paint %.2f ms per replacement\n", making / ROUNDS,
                painting / ROUNDS);

    // The limits of each place, at their worst
    Drawing::Limits limits = Drawing::PREVIEW_LIMITS;
    bool fast = true;  ///< as a preview is painted
    const auto timed = [&](const std::string& what, Items list) {
        const auto start = std::chrono::steady_clock::now();
        const auto d = made(std::move(list), limits);
        const auto built = std::chrono::steady_clock::now();
        Canvas page(842, 2);
        if (fast) {
            cairo_set_antialias(page.cr.get(), CAIRO_ANTIALIAS_FAST);
            cairo_set_tolerance(page.cr.get(), 0.25);
        }
        xoj::view::drawDrawing(*d, xoj::view::Context::createDefault(page.cr.get(), CAIRO_OPERATOR_MULTIPLY));
        cairo_surface_flush(page.surface.get());
        std::printf("%s: make %.1f ms, paint %.1f ms\n", what.c_str(), ms(start, built),
                    ms(built, std::chrono::steady_clock::now()));
    };
    for (const bool area: {false, true}) {
        limits = area ? Drawing::AREA_LIMITS : Drawing::PREVIEW_LIMITS;
        fast = !area;
        const std::string place = area ? "area" : "preview";
        std::mt19937 rng(1);
        std::uniform_real_distribution<double> at(0, 595);
        std::vector<PathStep> scribble{PathStep::move(0, 0)};
        while (scribble.size() < limits.steps) {
            scribble.push_back(PathStep::line(at(rng), at(rng) * 1.4));
        }
        timed(place + ", crossing lines, stroked", {path(scribble, RED, {}, 3)});
        timed(place + ", crossing lines, translucent", {path(scribble, HALF_RED, {}, 3)});
        timed(place + ", crossing lines, filled", {path(scribble, {}, HALF_RED)});
        timed(place + ", page-sized translucent ellipses", Items(limits.items, ellipse(0, 0, 595, 842, {}, HALF_RED)));
        // Seven turned boxes around all, and one more for each item, which is a group of its own: the most groups
        for (const bool clipped: {false, true}) {
            DrawingPlace outer;
            const auto turnedBox = [&](int degrees) {
                cairo_matrix_t turned{1, 0, 0, 1, 0, 0};
                cairo_matrix_translate(&turned, 297, 421);
                cairo_matrix_rotate(&turned, degrees * 0.0174533);
                cairo_matrix_translate(&turned, -297, -421);
                return DrawingPlace::Clip{turned, {20, 20, 555, 802}};
            };
            for (int i = 1; clipped && i <= 7; ++i) {
                outer.clips.push_back(turnedBox(3 * i));
            }
            Items list;
            for (size_t i = 0; i < (limits.items - 7) / 2; ++i) {
                auto own = std::make_shared<DrawingPlace>(outer);
                if (clipped) {
                    own->clips.push_back(turnedBox(static_cast<int>(i % 90)));
                }
                auto item = rect(0, 0, 595, 842, {}, HALF_RED);
                item.place = own;
                list.push_back(std::move(item));
            }
            timed(place + (clipped ? ", page-sized boxes in 8 turned clips" : ", the same boxes without clips"),
                  std::move(list));
        }
    }
    limits = Drawing::AREA_LIMITS;
    fast = false;

    // As many gradients as a place takes, each over a page at 200 %
    for (const bool area: {false, true}) {
        limits = area ? Drawing::AREA_LIMITS : Drawing::PREVIEW_LIMITS;
        fast = !area;
        for (const bool radial: {false, true}) {
            auto item = rect(0, 0, 595, 842, {});
            auto gradient = std::make_shared<DrawingGradient>();
            gradient->radial = radial;
            gradient->from = {297, 421};
            gradient->to = {595, 842};
            gradient->radius = 500;
            gradient->stops = {{0, RED}, {1, HALF_RED}};
            item.gradient = gradient;
            timed(std::string(area ? "area" : "preview") + (radial ? ", radial" : ", linear") +
                          " gradients over a page: " + std::to_string(limits.gradients),
                  Items(limits.gradients, item));
        }
    }
    limits = Drawing::AREA_LIMITS;
    fast = false;

    // As a plot of 700 pixels, at 200 %: one stroke as before, and as it is painted now
    for (const size_t n: {size_t{4000}, size_t{10000}}) {
        for (const bool noise: {false, true}) {
            const auto steps = plot(n, 350, noise);
            const auto d = made({path(steps, RED, {}, 2)}, Drawing::AREA_LIMITS);
            double atOnce = 0;
            double now = 0;
            for (int i = 0; i < 5; ++i) {
                Canvas a(350, 1, 2);
                Canvas b(350, 1, 2);
                auto start = std::chrono::steady_clock::now();
                strokeAtOnce(a.cr.get(), steps, 2);
                cairo_surface_flush(a.surface.get());
                atOnce += ms(start, std::chrono::steady_clock::now()) / 5;
                start = std::chrono::steady_clock::now();
                b.draw(*d);
                cairo_surface_flush(b.surface.get());
                now += ms(start, std::chrono::steady_clock::now()) / 5;
            }
            std::printf("%s of %zu points: one stroke %.1f ms, now %.1f ms\n", noise ? "noise" : "walk", n, atOnce,
                        now);
        }
    }
    timed("10000 bytes of text", {words(std::string(Drawing::MAX_TEXT_BYTES, 'x'), 0, 0, 8, 595)});
}
