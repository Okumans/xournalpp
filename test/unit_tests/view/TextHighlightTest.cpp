/*
 * Xournal++
 *
 * Rendering tests of highlighted text
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <cairo-pdf.h>
#include <cairo-svg.h>
#include <cairo.h>
#include <gtest/gtest.h>

#include "model/Text.h"
#include "util/Color.h"
#include "util/Matrix.h"
#include "util/raii/CairoWrappers.h"
#include "view/TextView.h"
#include "view/View.h"

namespace {
constexpr Color HIGHLIGHT{0x80ffff00U};
constexpr int WIDTH = 400;
constexpr int HEIGHT = 200;

struct Rgb {
    int r, g, b;
    bool operator==(const Rgb&) const = default;
};
constexpr Rgb PAPER{255, 255, 255};
/// Half yellow on white
bool isHighlight(Rgb c) { return c.r >= 254 && c.g >= 254 && c.b >= 126 && c.b <= 129; }

class Image {
public:
    explicit Image(const Text& text, double scale = 1.0):
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, WIDTH, HEIGHT), xoj::util::adopt) {
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_set_source_rgb(cr.get(), 1, 1, 1);
        cairo_paint(cr.get());
        cairo_scale(cr.get(), scale, scale);
        xoj::view::TextView(&text).draw(xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY));
        cairo_surface_flush(surface.get());
    }
    uint32_t raw(int x, int y) const {
        const auto* data = cairo_image_surface_get_data(surface.get());
        return reinterpret_cast<const uint32_t*>(data + y * cairo_image_surface_get_stride(surface.get()))[x];
    }
    Rgb at(int x, int y) const {
        const uint32_t v = raw(x, y);
        return {int((v >> 16U) & 0xffU), int((v >> 8U) & 0xffU), int(v & 0xffU)};
    }
    /// First and last highlighted column of a pixel row
    std::optional<std::pair<int, int>> span(int y) const {
        std::optional<std::pair<int, int>> result;
        for (int x = 0; x < WIDTH; ++x) {
            if (isHighlight(at(x, y))) {
                result = {result ? result->first : x, x};
            }
        }
        return result;
    }
    int count() const {
        int n = 0;
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                n += isHighlight(at(x, y));
            }
        }
        return n;
    }

private:
    xoj::util::CairoSurfaceSPtr surface;
};

std::unique_ptr<Text> make(const std::string& content, double size = 20) {
    auto text = std::make_unique<Text>();
    text->setFont(XojFont("Sans", size));
    text->setText(content);
    text->setColor(Colors::black);
    return text;
}
}  // namespace

TEST(TextHighlight, LiesOnThePaperBehindTheGlyphs) {
    auto text = make("MMMM");
    text->setHighlightRange(0, 4, HIGHLIGHT);
    Image image(*text);
    const auto box = text->getEffectiveBounds();
    EXPECT_TRUE(isHighlight(image.at(int(box.width) - 1, 1)));
    EXPECT_EQ(image.at(int(box.width) + 2, 1), PAPER);

    bool ink = false;
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x) {
            // The page below is not erased although the text is drawn with SOURCE
            ASSERT_EQ(image.raw(x, y) >> 24U, 0xffU) << x << "," << y;
            ink = ink || image.at(x, y) == Rgb{0, 0, 0};
        }
    }
    EXPECT_TRUE(ink) << "the glyphs keep their full color";
}

// Runs in different fonts, a superscript and other line heights: the box is one, without steps, gaps or seams
TEST(TextHighlight, IsOneEvenBandOverMixedFonts) {
    auto text = make("     ");
    text->setFontSize(1, 2, 40);
    text->setFont(XojFont("Sans", 20));
    text->setBold(2, 3, true);
    text->setAttribute(3, 4, Text::SUPERSCRIPT, true);
    text->setHighlightRange(0, 5, HIGHLIGHT);
    for (const double scale: {1.0, 1.37, 2.0}) {
        SCOPED_TRACE(scale);
        Image image(*text, scale);
        const auto box = text->getEffectiveBounds();
        for (int y = 1; y < int(box.height * scale) - 1; ++y) {
            for (int x = 0; x < int(box.width * scale) - 1; ++x) {
                ASSERT_TRUE(isHighlight(image.at(x, y))) << x << "," << y;
            }
        }
    }
}

TEST(TextHighlight, WrappedLinesHaveNoSeamAndStopAtTheText) {
    auto text = make("aaaa bbbb cccc", 20);
    text->setWrap(60);
    text->setHighlightRange(0, 14, HIGHLIGHT);
    Image image(*text, 1.37);
    const double height = text->getEffectiveBounds().height * 1.37;
    for (int y = 1; y < int(height) - 1; ++y) {
        ASSERT_LE(image.at(1, y).b, 129) << y;  // Highlight or ink, but no paper
    }
    // Only as wide as the words, not up to the wrap width or the edge of the layout
    const auto span = image.span(5);
    ASSERT_TRUE(span);
    EXPECT_LT(span->second, int(60 * 1.37));
}

TEST(TextHighlight, AnEmptyLineAndUnhighlightedWordsStayPlain) {
    auto text = make("ab\n\ncd");
    text->setHighlightRange(3, 6, HIGHLIGHT);
    Image image(*text);
    const double line = text->getEffectiveBounds().height / 3;
    EXPECT_FALSE(image.span(int(line * 0.1)));
    EXPECT_FALSE(image.span(int(line * 1.5)));
    EXPECT_TRUE(image.span(int(line * 2) + 2));
}

TEST(TextHighlight, FollowsRightToLeftAndMixedText) {
    // The first letters of Hebrew text are at its right end
    auto rtl = make("אבגדהוזח");
    rtl->setHighlightRange(0, 4, HIGHLIGHT);
    const auto right = Image(*rtl).span(2);
    ASSERT_TRUE(right);
    const double width = rtl->getEffectiveBounds().width;
    EXPECT_GT(right->first, int(width * 0.3));
    EXPECT_NEAR(right->second, width, 2);

    // Across a change of direction the visual range is in two pieces
    auto mixed = make("abcd אבגד");
    mixed->setHighlightRange(2, 9, HIGHLIGHT);
    Image image(*mixed);
    const auto span = image.span(2);
    ASSERT_TRUE(span);
    bool gap = false;
    for (int x = span->first; x <= span->second; ++x) {
        gap = gap || image.at(x, 2) == PAPER;
    }
    EXPECT_TRUE(gap);
}

TEST(TextHighlight, JustifiedWordsAndTheSpacesBetween) {
    auto text = make("aa bb cc dddddddddd");
    text->setWrap(110);
    text->setJustify(true);
    text->setColor(Colors::white);
    text->setHighlightRange(0, 8, HIGHLIGHT);
    const auto span = Image(*text).span(2);
    ASSERT_TRUE(span);
    EXPECT_EQ(span->first, 0);
    EXPECT_NEAR(span->second, 110, 2);
}

TEST(TextHighlight, TurnsAndScalesWithTheText) {
    auto text = make("        ");
    text->setHighlightRange(0, 8, HIGHLIGHT);
    const int upright = Image(*text).count();
    text->setTransformation(xoj::util::Matrix::TRANSLATION(150, 20).rotate(0.5).scale(2, 1));
    const int turned = Image(*text).count();
    EXPECT_NEAR(turned, 2 * upright, 0.12 * 2 * upright);
}

TEST(TextHighlight, TheNextLineDoesNotCoverDescenders) {
    auto plain = make("gjpqy\nMMMMM", 40);
    plain->setItalic(0, 5, true);
    auto marked = plain->cloneText();
    marked->setHighlightRange(0, 11, Color{0xffffff00U});
    Image a(*plain);
    Image b(*marked);
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x) {
            if (a.at(x, y) == Rgb{0, 0, 0}) {
                ASSERT_EQ(b.at(x, y), (Rgb{0, 0, 0})) << x << "," << y;
            }
        }
    }
}

namespace {
template <class Create>
std::string vectorOutput(const Text& text, Create create) {
    std::string out;
    cairo_surface_t* surface = create(
            +[](void* data, const unsigned char* bytes, unsigned int n) {
                static_cast<std::string*>(data)->append(reinterpret_cast<const char*>(bytes), n);
                return CAIRO_STATUS_SUCCESS;
            },
            &out, WIDTH, HEIGHT);
    cairo_t* cr = cairo_create(surface);
    xoj::view::TextView(&text).draw(xoj::view::Context::createDefault(cr, CAIRO_OPERATOR_MULTIPLY));
    cairo_destroy(cr);
    cairo_surface_finish(surface);
    EXPECT_EQ(cairo_surface_status(surface), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surface);
    return out;
}
}  // namespace

TEST(TextHighlight, ExportStaysVector) {
    auto text = make("Marked text");
    text->setHighlightRange(0, 6, HIGHLIGHT);
    const auto pdf = vectorOutput(*text, cairo_pdf_surface_create_for_stream);
    EXPECT_NE(pdf.find("/Font"), std::string::npos) << "the text is text";
    EXPECT_EQ(pdf.find("/Subtype /Image"), std::string::npos) << "and not a picture";
    const auto svg = vectorOutput(*text, cairo_svg_surface_create_for_stream);
    EXPECT_EQ(svg.find("<image"), std::string::npos);
}
