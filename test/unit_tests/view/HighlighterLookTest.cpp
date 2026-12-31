/*
 * Xournal++
 *
 * How highlighters look where they lie over each other (light pages), and how dark ones look on dark pages
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>

#include "config-features.h"  // for ENABLE_QPDF
#ifdef ENABLE_QPDF
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#endif

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "util/Color.h"
#include "view/DocumentView.h"
#include "view/HighlighterLook.h"

namespace {

constexpr Color YELLOW{0xff, 0xe0, 0x66};
constexpr Color ORANGE{0xff, 0xc0, 0x78};
constexpr Color GREEN{0x8c, 0xe9, 0x9a};
constexpr Color PINK{0xff, 0x79, 0xc6};
constexpr Color PURE_YELLOW{0xff, 0xff, 0x00};
constexpr Color WHITE{0xff, 0xff, 0xff};
constexpr Color BLACK{0x00, 0x00, 0x00};
constexpr Color DARK_GREY{0x40, 0x40, 0x40};
constexpr Color DARK_BLUE{0x00, 0x00, 0x80};
constexpr Color DARK_PAGE{0x24, 0x26, 0x2e};

constexpr int WIDTH = 200;
constexpr int HEIGHT = 120;

struct Rgb {
    int r, g, b;
};

Rgb operator-(Rgb a, Rgb b) { return {a.r - b.r, a.g - b.g, a.b - b.b}; }
int biggest(Rgb d) { return std::max({std::abs(d.r), std::abs(d.g), std::abs(d.b)}); }
double luma(Rgb c) { return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b; }

class Picture {
public:
    explicit Picture(int w = WIDTH, int h = HEIGHT):
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h)), cr(cairo_create(surface)) {}
    Picture(const Picture&) = delete;
    Picture(Picture&& o) noexcept: surface(std::exchange(o.surface, nullptr)), cr(std::exchange(o.cr, nullptr)) {}
    ~Picture() {
        if (cr) {
            cairo_destroy(cr);
        }
        if (surface) {
            cairo_surface_destroy(surface);
        }
    }
    Rgb at(int x, int y) const {
        cairo_surface_flush(surface);
        const unsigned char* p = cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface);
        uint32_t v;
        std::memcpy(&v, p + 4 * x, 4);
        return {static_cast<int>((v >> 16) & 0xff), static_cast<int>((v >> 8) & 0xff), static_cast<int>(v & 0xff)};
    }
    cairo_surface_t* surface;
    cairo_t* cr;
};

class Sheet {
public:
    explicit Sheet(Color background = WHITE): doc(&handler), page(std::make_shared<XojPage>(WIDTH, HEIGHT)) {
        auto write = DocumentWrite::unshared(doc);
        page->setBackgroundType(write, PageType("plain"));
        page->setBackgroundColor(write, background);
    }

    Stroke* highlight(Color color, double x1, double y1, double x2, double y2, double width = 20, int fill = -1,
                      size_t layer = 0, bool dashed = false) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::HIGHLIGHTER);
        s->setColor(color);
        s->setWidth(width);
        s->setFill(fill);
        if (dashed) {
            LineStyle style;
            style.setDashes({8.0, 8.0});
            s->setLineStyle(style);
            s->setStrokeCapStyle(StrokeCapStyle::BUTT);
        }
        s->addPoint(Point(x1, y1));
        s->addPoint(Point(x2, y2));
        return add(std::move(s), layer);
    }

    Stroke* add(std::unique_ptr<Stroke> s, size_t layer = 0) {
        auto write = DocumentWrite::unshared(doc);
        while (page->getLayerCount() <= layer) {
            page->addLayer(write, new Layer());
        }
        Stroke* raw = s.get();
        page->getLayers()[layer]->addElement(write, std::move(s));
        return raw;
    }

    Picture draw(double zoom = 1.0) const {
        Picture pic(static_cast<int>(WIDTH * zoom), static_cast<int>(HEIGHT * zoom));
        cairo_scale(pic.cr, zoom, zoom);
        DocumentView view;
        view.drawPage(page, pic.cr, false, xoj::view::BACKGROUND_WITHOUT_PDF);
        return pic;
    }

    /// Only these pixels, wiped and drawn again, the way rerenderRectangle() does it
    void drawPart(Picture& pic, int x, int y, int w, int h, double zoom) const {
        cairo_save(pic.cr);
        cairo_identity_matrix(pic.cr);  // draw() left the zoom on it
        cairo_rectangle(pic.cr, x, y, w, h);
        cairo_clip(pic.cr);
        cairo_set_operator(pic.cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(pic.cr);
        cairo_set_operator(pic.cr, CAIRO_OPERATOR_OVER);
        cairo_scale(pic.cr, zoom, zoom);
        DocumentView view;
        view.drawPage(page, pic.cr, false, xoj::view::BACKGROUND_WITHOUT_PDF);
        cairo_restore(pic.cr);
    }

    DocumentHandler handler;
    Document doc;
    PageRef page;
};

/// `over` on `below` with MULTIPLY at `alpha`, `below` in 0..255
Rgb multiplied(Rgb below, Color over, double alpha = 0.47) {
    const auto channel = [&](int b, int c) {
        return static_cast<int>(std::lround(b * (1 - alpha + alpha * c / 255.0)));
    };
    return {channel(below.r, over.red), channel(below.g, over.green), channel(below.b, over.blue)};
}

Rgb darkened(Rgb c) {
    return {static_cast<int>(std::lround(c.r * 0.88)), static_cast<int>(std::lround(c.g * 0.88)),
            static_cast<int>(std::lround(c.b * 0.88))};
}

constexpr Rgb PAPER{255, 255, 255};

#define EXPECT_RGB_NEAR(actual, expected)                                                                             \
    do {                                                                                                              \
        const Rgb a_ = (actual);                                                                                      \
        const Rgb e_ = (expected);                                                                                    \
        EXPECT_LE(biggest(a_ - e_), 3) << "got " << a_.r << "," << a_.g << "," << a_.b << " expected " << e_.r << "," \
                                       << e_.g << "," << e_.b;                                                        \
    } while (false)

// --- Light pages ----------------------------------------------------------------------------------------------------

TEST(HighlighterLook, overlapOfTwoColorsIsALittleDarkerOnALightPage) {
    Sheet sheet;
    sheet.highlight(YELLOW, 20, 60, 120, 60);
    sheet.highlight(ORANGE, 80, 60, 180, 60);
    const Picture pic = sheet.draw();

    EXPECT_RGB_NEAR(pic.at(100, 60), darkened(multiplied(multiplied(PAPER, YELLOW), ORANGE)));
    // Alone, nothing changes
    EXPECT_RGB_NEAR(pic.at(40, 60), multiplied(PAPER, YELLOW));
    EXPECT_RGB_NEAR(pic.at(160, 60), multiplied(PAPER, ORANGE));
}

TEST(HighlighterLook, sameColorDoesNotGetDarkStripes) {
    Sheet sheet;
    sheet.highlight(YELLOW, 20, 60, 120, 60);
    sheet.highlight(YELLOW, 80, 60, 180, 60);
    EXPECT_RGB_NEAR(sheet.draw().at(100, 60), multiplied(multiplied(PAPER, YELLOW), YELLOW));
}

TEST(HighlighterLook, onceForEachStrokeWhateverLiesBelow) {
    Sheet sheet;
    sheet.highlight(YELLOW, 20, 60, 180, 60);
    sheet.highlight(ORANGE, 50, 60, 150, 60);
    sheet.highlight(GREEN, 80, 60, 120, 60);
    // Orange darkens once over yellow, green once over both
    EXPECT_RGB_NEAR(sheet.draw().at(100, 60),
                    darkened(multiplied(darkened(multiplied(multiplied(PAPER, YELLOW), ORANGE)), GREEN)));
}

// One which is not seen on the paper must not show by what it does to another
TEST(HighlighterLook, invisibleHighlighterTakesNoPartBelowOrAbove) {
    constexpr Color NEARLY_WHITE{0xfc, 0xfb, 0xfa};
    for (Color invisible: {WHITE, NEARLY_WHITE}) {
        for (bool invisibleBelow: {true, false}) {
            const Color first = invisibleBelow ? invisible : ORANGE;
            const Color second = invisibleBelow ? ORANGE : invisible;
            Sheet sheet;
            sheet.highlight(first, 20, 60, 120, 60);
            sheet.highlight(second, 80, 60, 180, 60);
            SCOPED_TRACE(invisibleBelow ? "below" : "above");
            EXPECT_RGB_NEAR(sheet.draw().at(100, 60), multiplied(multiplied(PAPER, first), second));

            // The previews of the tools ask the page
            const Range box(20, 50, 180, 70);
            EXPECT_TRUE(xoj::view::highlightsToDarken(*sheet.page, second, box).empty() ||
                        xoj::view::highlightsToDarken(*sheet.page, second, box).front()->getColor() == second);
            EXPECT_TRUE(xoj::view::highlightsToDarken(*sheet.page, invisible, box).empty());
        }
    }
}

TEST(HighlighterLook, aPaleHighlighterWhichIsSeenStillCounts) {
    constexpr Color PALE{0xf0, 0xf0, 0xf0};
    Sheet sheet;
    sheet.highlight(PALE, 20, 60, 120, 60);
    sheet.highlight(ORANGE, 80, 60, 180, 60);
    EXPECT_RGB_NEAR(sheet.draw().at(100, 60), darkened(multiplied(multiplied(PAPER, PALE), ORANGE)));
}

TEST(HighlighterLook, filledHighlighterDarkensWhereItLiesOver) {
    Sheet sheet;
    sheet.highlight(YELLOW, 100, 20, 100, 100, 6);
    auto s = std::make_unique<Stroke>();
    s->setToolType(StrokeTool::HIGHLIGHTER);
    s->setColor(ORANGE);
    s->setWidth(4);
    s->setFill(128);
    for (auto [x, y]: {std::pair{40, 30}, {160, 30}, {160, 90}, {40, 90}, {40, 30}}) {
        s->addPoint(Point(x, y));
    }
    sheet.add(std::move(s));
    const Picture pic = sheet.draw();
    EXPECT_RGB_NEAR(pic.at(100, 60), darkened(multiplied(multiplied(PAPER, YELLOW), ORANGE, 128 / 255.0)));
    EXPECT_RGB_NEAR(pic.at(60, 60), multiplied(PAPER, ORANGE, 128 / 255.0));
}

TEST(HighlighterLook, dashedStrokeDarkensItsDashesOnly) {
    Sheet sheet;
    sheet.highlight(YELLOW, 10, 60, 190, 60, 30);
    // Dashes of 8 with gaps of 8: 16..24 is a gap, 24..32 a dash (from x = 8 on)
    sheet.highlight(ORANGE, 8, 60, 188, 60, 6, -1, 0, true);
    const Picture pic = sheet.draw();
    EXPECT_RGB_NEAR(pic.at(19, 60), multiplied(PAPER, YELLOW));
    EXPECT_RGB_NEAR(pic.at(12, 60), darkened(multiplied(multiplied(PAPER, YELLOW), ORANGE)));
}

TEST(HighlighterLook, acrossLayersInTheOrderOfDrawing) {
    Sheet sheet;
    sheet.highlight(YELLOW, 20, 60, 120, 60, 20, -1, 0);
    sheet.highlight(ORANGE, 80, 60, 180, 60, 20, -1, 1);
    EXPECT_RGB_NEAR(sheet.draw().at(100, 60), darkened(multiplied(multiplied(PAPER, YELLOW), ORANGE)));
}

TEST(HighlighterLook, partOfThePageEqualsTheSamePartOfTheWholePage) {
    Sheet sheet;
    sheet.highlight(YELLOW, 20, 30, 180, 90, 20);
    sheet.highlight(ORANGE, 20, 90, 180, 30, 14, -1, 1);
    sheet.highlight(GREEN, 20, 60, 180, 60, 10, 100);
    for (double zoom: {1.0, 1.37, 2.5}) {
        const Picture whole = sheet.draw(zoom);
        for (const auto [x, y, w, h]:
             {std::array<double, 4>{90.3, 50.2, 20.1, 17.7}, {0, 0, 61.5, 120}, {140, 20, 55, 25}}) {
            Picture part = sheet.draw(zoom);
            sheet.drawPart(part, static_cast<int>(x * zoom), static_cast<int>(y * zoom),
                           static_cast<int>(std::ceil(w * zoom)), static_cast<int>(std::ceil(h * zoom)), zoom);
            int different = 0;
            for (int py = 0; py < static_cast<int>(HEIGHT * zoom); py++) {
                for (int px = 0; px < static_cast<int>(WIDTH * zoom); px++) {
                    const int d = biggest(whole.at(px, py) - part.at(px, py));
                    different += d > 4;  // the edges of the existing painting already differ by up to 3
                }
            }
            EXPECT_EQ(different, 0) << "zoom " << zoom << " part " << x << "," << y;
        }
    }
}

// --- Dark pages -----------------------------------------------------------------------------------------------------

TEST(HighlighterLook, lightColorsStayAsTheyAreOnADarkPage) {
    for (Color color: {YELLOW, ORANGE, GREEN, PINK, PURE_YELLOW, WHITE}) {
        Sheet sheet(DARK_PAGE);
        sheet.highlight(color, 20, 60, 180, 60);
        sheet.highlight(ORANGE, 100, 20, 100, 100);
        const Picture pic = sheet.draw();
        const auto screen = [&](Rgb b, Color c) {
            const auto channel = [](int b, int c) {
                return static_cast<int>(std::lround(b + (255 - b) * 0.47 * c / 255.0));
            };
            return Rgb{channel(b.r, c.red), channel(b.g, c.green), channel(b.b, c.blue)};
        };
        const Rgb page{DARK_PAGE.red, DARK_PAGE.green, DARK_PAGE.blue};
        EXPECT_RGB_NEAR(pic.at(40, 60), screen(page, color));
        EXPECT_RGB_NEAR(pic.at(100, 60), screen(screen(page, color), ORANGE));
    }
}

TEST(HighlighterLook, blackDarkGreyAndDarkBlueDarkenOnADarkPage) {
    for (Color below: {PURE_YELLOW, PINK, WHITE, Color{0x00, 0xff, 0x00}}) {
        for (Color dark: {BLACK, DARK_GREY, DARK_BLUE}) {
            Sheet sheet(DARK_PAGE);
            sheet.highlight(below, 20, 60, 180, 60);
            sheet.highlight(dark, 100, 20, 100, 100);
            const Picture pic = sheet.draw();
            EXPECT_LT(luma(pic.at(100, 60)), luma(pic.at(40, 60)) - 5)
                    << "below " << uint32_t(below) << " dark " << uint32_t(dark);
        }
    }
}

TEST(HighlighterLook, noColorBetweenBlackAndTheLightOnesVanishesOnADarkPage) {
    // Greys and dark hues, from black up to light ones
    std::vector<Color> colors;
    for (int v = 0; v <= 0xff; v += 8) {
        const auto u = static_cast<uint8_t>(v);
        colors.emplace_back(u, u, u);
        colors.emplace_back(u, 0, 0);
        colors.emplace_back(0, u, 0);
        colors.emplace_back(0, 0, u);
        colors.emplace_back(u, 0, u);
        colors.emplace_back(u, u, 0);
        colors.emplace_back(0, u, u);
    }
    for (Color below: {PURE_YELLOW, PINK, WHITE, Color{0x00, 0xff, 0x00}}) {
        for (Color color: colors) {
            Sheet sheet(DARK_PAGE);
            sheet.highlight(below, 20, 60, 180, 60);
            sheet.highlight(color, 100, 20, 100, 100);
            const Picture pic = sheet.draw();
            EXPECT_GE(biggest(pic.at(100, 60) - pic.at(40, 60)), 6)
                    << "below " << std::hex << uint32_t(below) << " color " << uint32_t(color);
        }
    }
}

// --- PDF ------------------------------------------------------------------------------------------------------------

#ifdef ENABLE_QPDF
TEST(HighlighterLook, pdfStaysVectors) {
    for (Color background: {WHITE, DARK_PAGE}) {
        Sheet sheet(background);
        sheet.highlight(YELLOW, 20, 60, 120, 60);
        sheet.highlight(ORANGE, 80, 60, 180, 60);
        sheet.highlight(BLACK, 40, 80, 160, 80);
        sheet.highlight(GREEN, 100, 20, 100, 100, 10, 100);
        std::string pdf;
        const auto write = [](void* closure, const unsigned char* data, unsigned int length) {
            static_cast<std::string*>(closure)->append(reinterpret_cast<const char*>(data), length);
            return CAIRO_STATUS_SUCCESS;
        };
        cairo_surface_t* surface = cairo_pdf_surface_create_for_stream(write, &pdf, WIDTH, HEIGHT);
        cairo_t* cr = cairo_create(surface);
        DocumentView view;
        view.drawPage(sheet.page, cr, true, xoj::view::BACKGROUND_WITHOUT_PDF);
        cairo_show_page(cr);
        cairo_destroy(cr);
        cairo_surface_finish(surface);
        ASSERT_EQ(cairo_surface_status(surface), CAIRO_STATUS_SUCCESS);
        cairo_surface_destroy(surface);

        QPDF qpdf;
        qpdf.processMemoryFile("test", pdf.data(), pdf.size());
        for (auto& object: qpdf.getAllObjects()) {
            if (object.isStream()) {
                auto subtype = object.getDict().getKey("/Subtype");
                EXPECT_FALSE(subtype.isName() && subtype.getName() == "/Image") << "a raster image in the PDF";
            }
        }
    }
}
#endif

}  // namespace
