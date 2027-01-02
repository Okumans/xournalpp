/*
 * Xournal++
 *
 * DrawingText: Drawing <-> JSON <-> zlib <-> PNG xoDW chunk, text lines, limits, fuzzing and bombs
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <pango/pango.h>
#include <zlib.h>

#include "model/Drawing.h"
#include "model/DrawingText.h"
#include "util/Json.h"
#include "util/PngChunk.h"
#include "util/raii/CairoWrappers.h"
#include "view/DrawingView.h"
#include "view/View.h"

namespace {

constexpr Color PAPER{0xf9, 0xf0, 0x6b, 0xff};
constexpr Color INK{0x1e, 0x1e, 0x1e, 0xff};
constexpr Color RED{255, 0, 0, 255};
constexpr Color GREEN{0, 255, 0, 255};
constexpr Color BLUE{0, 0, 255, 255};

std::shared_ptr<const std::string> makePng(int w, int h, uint8_t r = 200, uint8_t g = 80, uint8_t b = 40) {
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_set_source_rgb(cr.get(), r / 255.0, g / 255.0, b / 255.0);
    cairo_paint(cr.get());
    cairo_set_source_rgb(cr.get(), b / 255.0, r / 255.0, g / 255.0);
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

std::string zlibPackRaw(std::string_view raw) {
    z_stream zs{};
    EXPECT_EQ(deflateInit(&zs, Z_DEFAULT_COMPRESSION), Z_OK);
    std::string out;
    char buf[16384];
    size_t offset = 0;
    while (true) {
        if (zs.avail_in == 0 && offset < raw.size()) {
            const auto step = static_cast<uInt>(std::min<size_t>(raw.size() - offset, 0x40000000U));
            zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(raw.data() + offset));
            zs.avail_in = step;
            offset += step;
        }
        const int flush = (offset == raw.size()) ? Z_FINISH : Z_NO_FLUSH;
        zs.next_out = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = sizeof(buf);
        const int ret = deflate(&zs, flush);
        out.append(buf, sizeof(buf) - zs.avail_out);
        if (ret == Z_STREAM_END) {
            break;
        }
        EXPECT_EQ(ret, Z_OK);
    }
    deflateEnd(&zs);
    return out;
}

std::vector<uint32_t> render(const Drawing& drawing, int size = 200, double zoom = 2.0, double origin = 0.0) {
    const int px = static_cast<int>(std::ceil(size * zoom));
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px), xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_scale(cr.get(), zoom, zoom);
    cairo_translate(cr.get(), -origin, -origin);
    xoj::view::drawDrawing(drawing, xoj::view::Context::createDefault(cr.get(), CAIRO_OPERATOR_MULTIPLY, 1));
    EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS);
    cairo_surface_flush(surface.get());
    const int stride = cairo_image_surface_get_stride(surface.get());
    const auto* data = cairo_image_surface_get_data(surface.get());
    std::vector<uint32_t> out;
    out.reserve(static_cast<size_t>(px) * static_cast<size_t>(px));
    for (int y = 0; y < px; ++y) {
        const auto* row = reinterpret_cast<const uint32_t*>(data + y * stride);
        out.insert(out.end(), row, row + px);
    }
    return out;
}

/// Counts pixels where any ARGB channel differs by more than `tolerance`
size_t differingPixels(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int tolerance = 0) {
    EXPECT_EQ(a.size(), b.size());
    size_t diff = 0;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (a[i] == b[i]) {
            continue;
        }
        if (tolerance == 0) {
            ++diff;
            continue;
        }
        for (int shift: {0, 8, 16, 24}) {
            const int ca = static_cast<int>((a[i] >> shift) & 0xffU);
            const int cb = static_cast<int>((b[i] >> shift) & 0xffU);
            if (std::abs(ca - cb) > tolerance) {
                ++diff;
                break;
            }
        }
    }
    return diff;
}

/// Maximum per-channel difference of 3x3 box-averaged pixels (distinguishes subpixel AA phase from missing/shifted ink)
int maxBlurredChannelDiff(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int width) {
    EXPECT_EQ(a.size(), b.size());
    const int height = width > 0 ? static_cast<int>(a.size()) / width : 0;
    int worst = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
            if (a[idx] == b[idx]) {
                continue;
            }
            for (int shift: {0, 8, 16, 24}) {
                int sumA = 0;
                int sumB = 0;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = y + dy;
                    if (ny < 0 || ny >= height) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx;
                        if (nx < 0 || nx >= width) {
                            continue;
                        }
                        const size_t ni =
                                static_cast<size_t>(ny) * static_cast<size_t>(width) + static_cast<size_t>(nx);
                        sumA += static_cast<int>((a[ni] >> shift) & 0xffU);
                        sumB += static_cast<int>((b[ni] >> shift) & 0xffU);
                        ++n;
                    }
                }
                worst = std::max(worst, std::abs(sumA - sumB) / std::max(1, n));
            }
        }
    }
    return worst;
}

bool systemHasGlyphs(std::string_view text, const XojFont& font, bool rtl = false) {
    auto layout = Drawing::layoutLine(Drawing::trimLineEnd(text), font, rtl);
    return pango_layout_get_unknown_glyphs_count(layout.get()) == 0;
}

double naturalWidthOf(std::string_view text, const XojFont& font, bool rtl = false) {
    auto layout = Drawing::layoutLine(Drawing::trimLineEnd(text), font, rtl);
    PangoLayoutLine* line = pango_layout_get_line_readonly(layout.get(), 0);
    PangoRectangle logical{};
    if (line) {
        pango_layout_line_get_extents(line, nullptr, &logical);
    }
    return pango_units_to_double(logical.width);
}

std::shared_ptr<const Drawing> makeDrawing(std::vector<DrawingItem> items,
                                           const Drawing::Limits& limits = Drawing::ELEMENT_LIMITS) {
    Drawing::Problem problem;
    auto d = Drawing::make(std::move(items), problem, limits);
    EXPECT_TRUE(d) << problem.what;
    return d;
}

DrawingItem makeText(std::string text, double x, double y, double size, double wrap = 0, const char* family = "Sans",
                     Color color = INK) {
    DrawingItem item;
    item.type = DrawingItem::Type::Text;
    item.text = std::move(text);
    item.box = {x, y, wrap, 0};
    item.font = XojFont(family, size);
    item.fill = color;
    return item;
}

DrawingItem makeRect(double x, double y, double w, double h, std::optional<Color> stroke, std::optional<Color> fill,
                     double width = 1) {
    DrawingItem item;
    item.type = DrawingItem::Type::Path;
    item.path = {PathStep::move(x, y), PathStep::line(x + w, y), PathStep::line(x + w, y + h), PathStep::line(x, y + h),
                 PathStep::close()};
    item.stroke = stroke;
    item.fill = fill;
    item.width = width;
    return item;
}

}  // namespace

TEST(DrawingText, stickyNoteFormatMatchesDesign) {
    DrawingItem note;
    note.type = DrawingItem::Type::Path;
    note.path = {PathStep::move(0, 0),     PathStep::line(160, 0), PathStep::line(160, 106),
                 PathStep::line(146, 120), PathStep::line(0, 120), PathStep::close()};
    note.fill = PAPER;

    DrawingItem text = makeText("Ask before the exam: only page 12", 10, 10, 12, 140, "Sans", INK);

    // Hidden item (from a group scaled to 0) must be omitted when written
    DrawingItem hidden = makeRect(0, 0, 10, 10, RED, BLUE);
    auto hiddenPlace = std::make_shared<DrawingPlace>();
    hiddenPlace->hidden = true;
    hidden.place = hiddenPlace;

    const auto drawing = makeDrawing({note, text, hidden});
    ASSERT_TRUE(drawing);
    const auto written = xoj::drawing::toJson(*drawing, "Ask before the exam: only page 12");
    ASSERT_TRUE(written) << written.problem;

    // Verify exact JSON structure and key names from section 1.2
    const auto parsed = xoj::json::parse(written.bytes);
    ASSERT_TRUE(parsed);
    const auto& root = std::get<xoj::json::Object>(parsed->data);
    const auto* wordsVal = xoj::json::find(root, "words");
    ASSERT_TRUE(wordsVal);
    EXPECT_EQ(std::get<std::string>(wordsVal->data), "Ask before the exam: only page 12");

    const auto& items = std::get<xoj::json::Array>(xoj::json::find(root, "items")->data);
    ASSERT_EQ(items.size(), 2U) << "hidden item omitted";

    const auto& p0 = std::get<xoj::json::Object>(items[0].data);
    EXPECT_EQ(std::get<std::string>(xoj::json::find(p0, "type")->data), "path");
    EXPECT_EQ(std::get<std::string>(xoj::json::find(p0, "d")->data), "M0 0L160 0L160 106L146 120L0 120Z");
    EXPECT_EQ(std::get<std::string>(xoj::json::find(p0, "fill")->data), "#f9f06bff");
    EXPECT_EQ(xoj::json::find(p0, "line"), nullptr);
    EXPECT_EQ(xoj::json::find(p0, "matrix"), nullptr);

    const auto& t1 = std::get<xoj::json::Object>(items[1].data);
    EXPECT_EQ(std::get<std::string>(xoj::json::find(t1, "type")->data), "text");
    EXPECT_EQ(std::get<std::string>(xoj::json::find(t1, "fill")->data), "#1e1e1eff");
    const auto& fontArr = std::get<xoj::json::Array>(xoj::json::find(t1, "font")->data);
    EXPECT_EQ(std::get<std::string>(fontArr[0].data), "Sans");
    EXPECT_EQ(std::get<int64_t>(fontArr[1].data), 12);

    // Round-trip through PNG xoDW chunk gives exact pixels
    const auto png = makePng(160, 120);
    std::string problem;
    const auto withChunk = xoj::drawing::writeIntoPng(*png, *drawing, "Ask before the exam: only page 12", problem);
    ASSERT_TRUE(withChunk.has_value()) << problem;

    const auto back = xoj::drawing::readFromPng(*withChunk);
    ASSERT_TRUE(back.drawing) << back.problem;
    EXPECT_TRUE(back.hasWords);
    EXPECT_EQ(back.words, "Ask before the exam: only page 12");
    EXPECT_EQ(render(*drawing, 170, 2.0), render(*back.drawing, 170, 2.0));
}

TEST(DrawingText, jpegImageAndInvisibleClickableItemsRoundTrip) {
    // Generate a valid 8x8 JPEG in memory via GdkPixbuf
    xoj::util::GObjectSPtr<GdkPixbuf> pb(gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 8, 8), xoj::util::adopt);
    gdk_pixbuf_fill(pb.get(), 0x3366ccffU);
    gchar* buf = nullptr;
    gsize len = 0;
    GError* err = nullptr;
    ASSERT_TRUE(gdk_pixbuf_save_to_buffer(pb.get(), &buf, &len, "jpeg", &err, nullptr))
            << (err ? err->message : "jpeg save failed");
    auto jpeg = std::make_shared<const std::string>(buf, len);
    g_free(buf);

    DrawingItem img;
    img.type = DrawingItem::Type::Image;
    img.image = jpeg;
    img.box = {5, 5, 24, 24};
    img.id = "photo";

    // Invisible items with ids (no fill, no stroke) must round-trip for click hit-testing
    DrawingItem hitPath = makeRect(30, 10, 40, 20, std::nullopt, std::nullopt);
    hitPath.id = "staff-line";

    DrawingItem hitEllipse;
    hitEllipse.type = DrawingItem::Type::Ellipse;
    hitEllipse.box = {80, 10, 20, 20};
    hitEllipse.id = "hotspot";

    const auto drawing = makeDrawing({img, hitPath, hitEllipse});
    ASSERT_TRUE(drawing);
    const auto packed = xoj::drawing::pack(*drawing);
    ASSERT_TRUE(packed) << packed.problem;
    const auto back = xoj::drawing::unpack(packed.bytes);
    ASSERT_TRUE(back.drawing) << back.problem;
    ASSERT_EQ(back.drawing->items().size(), 3U);
    EXPECT_EQ(back.drawing->items()[0].id, "photo");
    EXPECT_EQ(back.drawing->items()[1].id, "staff-line");
    EXPECT_EQ(back.drawing->items()[1].path.size(), 5U);
    EXPECT_EQ(back.drawing->items()[2].id, "hotspot");
    EXPECT_EQ(render(*drawing, 120, 2.0), render(*back.drawing, 120, 2.0));
}

TEST(DrawingText, perPieceFontAndFillOnSameBaselineReadFromJson) {
    const double w1 = naturalWidthOf("Red ", XojFont("Sans", 12));
    const double w2 = naturalWidthOf("Blue", XojFont("Serif", 14));
    const std::string json = R"({"items":[{"type":"text","font":["Sans",12],"fill":"#000000ff","lines":[)"
                             R"(["Red ",10,30,)" +
                             std::to_string(w1) + R"(,{"fill":"#ff0000ff"}],["Blue",50,30,)" + std::to_string(w2) +
                             R"(,{"font":["Serif",14],"fill":"#0000ffff"}]]}],"words":"Red Blue"})";
    const auto res = xoj::drawing::fromJson(json);
    ASSERT_TRUE(res.drawing) << res.problem;
    EXPECT_EQ(res.words, "Red Blue");
    ASSERT_EQ(res.drawing->items().size(), 1U);
    EXPECT_EQ(res.drawing->items()[0].text, "Red Blue");

    const auto pixels = render(*res.drawing, 120, 2.0);
    bool sawRed = false;
    bool sawBlue = false;
    for (const uint32_t px: pixels) {
        const uint8_t r = static_cast<uint8_t>((px >> 16) & 0xffU);
        const uint8_t g = static_cast<uint8_t>((px >> 8) & 0xffU);
        const uint8_t b = static_cast<uint8_t>(px & 0xffU);
        if (r > 120 && g < 20 && b < 20) {
            sawRed = true;
        }
        if (b > 120 && r < 20 && g < 20) {
            sawBlue = true;
        }
    }
    EXPECT_TRUE(sawRed);
    EXPECT_TRUE(sawBlue);
}

TEST(DrawingText, rejectsMalformedDrawingJson) {
    const char* const BAD_ITEMS[] = {
            // Color missing alpha (#rrggbb instead of #rrggbbaa)
            R"({"items":[{"type":"path","d":"M0 0L10 0","line":"#ff0000"}],"words":"k"})",
            // Unknown path command
            R"({"items":[{"type":"path","d":"M0 0A5 5 0 0 1 10 0"}],"words":"k"})",
            // Path not starting with M
            R"({"items":[{"type":"path","d":"L10 10"}],"words":"k"})",
            // Singular matrix
            R"({"items":[{"type":"path","d":"M0 0L1 1","matrix":[0,0,0,0,0,0]}],"words":"k"})",
            // More than 8 clips
            R"({"items":[{"type":"path","d":"M0 0L1 1","clip":[[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10],[1,0,0,1,0,0,0,0,10,10]]}],"words":"k"})",
            // Gradient with 1 stop
            R"({"items":[{"type":"path","d":"M0 0L1 1","fill":{"from":[0,0],"to":[1,0],"stops":[[0,"#000000ff"]]}}],"words":"k"})",
            // Gradient stops out of order
            R"({"items":[{"type":"path","d":"M0 0L1 1","fill":{"from":[0,0],"to":[1,0],"stops":[[0.8,"#000000ff"],[0.2,"#ffffffff"]]}}],"words":"k"})",
            // Negative ellipse width
            R"({"items":[{"type":"ellipse","x":0,"y":0,"width":-1,"height":5}],"words":"k"})",
            // Invalid base64 & non-zero base64 padding bits
            R"({"items":[{"type":"image","x":0,"y":0,"width":5,"height":5,"data":"not!base64"}],"words":"k"})",
            R"({"items":[{"type":"image","x":0,"y":0,"width":5,"height":5,"data":"AB=="}],"words":"k"})",
            // Internal newline inside a single text line piece
            R"({"items":[{"type":"text","font":["Sans",12],"fill":"#000000ff","lines":[["a\nb",0,12,20]]}],"words":"k"})",
            // Wrong type for rtl
            R"({"items":[{"type":"text","font":["Sans",12],"fill":"#000000ff","lines":[["a",0,12,8,{"rtl":1}]]}],"words":"k"})",
    };
    for (const char* json: BAD_ITEMS) {
        const auto res = xoj::drawing::fromJson(json);
        EXPECT_FALSE(res.drawing) << json;
        EXPECT_TRUE(res.hasWords) << json;
        EXPECT_EQ(res.words, "k") << json;
    }

    // Invalid top-level "words" rejects without setting hasWords
    const auto badWords = xoj::drawing::fromJson(R"({"items":[],"words":123})");
    EXPECT_FALSE(badWords.drawing);
    EXPECT_FALSE(badWords.hasWords);
}

TEST(DrawingText, forwardCompatibilityUnderscoreAndUnknownPreservesWords) {
    // Names starting with '_' are ignored everywhere (root, item, gradient, text line options)
    const std::string withUnderscore = R"({
        "_description":"sticky note",
        "items":[
            {"type":"path","_role":"bg","d":"M0 0L20 0L20 20Z",
             "fill":{"from":[0,0],"to":[20,0],"_space":"srgb","stops":[[0,"#ff0000ff"],[1,"#0000ffff"]]}},
            {"type":"text","font":["Sans",12],"fill":"#000000ff",
             "lines":[["hi",0,12,)" + std::to_string(naturalWidthOf("hi", XojFont("Sans", 12))) +
                                       R"(,{"_hint":1}]]}
        ],
        "words":"hi"
    })";
    const auto ok = xoj::drawing::fromJson(withUnderscore);
    ASSERT_TRUE(ok.drawing) << ok.problem;
    EXPECT_EQ(ok.words, "hi");

    // Unknown item type: drawing is nullptr, but words still counts
    const auto unknownType =
            xoj::drawing::fromJson(R"({"items":[{"type":"mesh","points":[1,2]}],"words":"searchable words"})");
    EXPECT_FALSE(unknownType.drawing);
    EXPECT_TRUE(unknownType.hasWords);
    EXPECT_EQ(unknownType.words, "searchable words");

    // Unknown field on a known item (e.g. future "dash"): drawing is nullptr, words still counts
    const auto unknownField = xoj::drawing::fromJson(
            R"({"items":[{"type":"path","d":"M0 0L10 0","line":"#000000ff","dash":[4,2]}],"words":"still here"})");
    EXPECT_FALSE(unknownField.drawing);
    EXPECT_TRUE(unknownField.hasWords);
    EXPECT_EQ(unknownField.words, "still here");

    // Unknown field in text line options
    const auto unknownLineOpt = xoj::drawing::fromJson(
            R"({"items":[{"type":"text","font":["Sans",12],"fill":"#000000ff","lines":[["a",0,12,8,{"underline":true}]]}],"words":"keep"})");
    EXPECT_FALSE(unknownLineOpt.drawing);
    EXPECT_TRUE(unknownLineOpt.hasWords);
    EXPECT_EQ(unknownLineOpt.words, "keep");

    // Unknown top-level field (not starting with '_'): refused without trusting words
    const auto unknownTop = xoj::drawing::fromJson(R"({"items":[],"words":"no","blend":"multiply"})");
    EXPECT_FALSE(unknownTop.drawing);
    EXPECT_FALSE(unknownTop.hasWords);
}

TEST(DrawingText, linesArabicThaiBidiEmptyAndMissingGlyph) {
    // Empty line in the middle becomes ["\n", x, y, 0] and paints nothing for it
    {
        const auto d = makeDrawing({makeText("first\n\nthird", 10, 10, 12)});
        ASSERT_TRUE(d);
        ASSERT_EQ(d->items()[0].lines.size(), 3U);
        EXPECT_EQ(d->items()[0].lines[1].text, "\n");
        EXPECT_EQ(d->items()[0].lines[1].width, 0.0);
        const auto packed = xoj::drawing::pack(*d, "first\n\nthird");
        ASSERT_TRUE(packed) << packed.problem;
        const auto back = xoj::drawing::unpack(packed.bytes);
        ASSERT_TRUE(back.drawing) << back.problem;
        EXPECT_EQ(back.drawing->items()[0].text, "first\n\nthird");
        EXPECT_EQ(render(*d, 150, 2.0), render(*back.drawing, 150, 2.0));
    }

    // Missing letter (U+0378, unassigned in Unicode): Drawing::make succeeds, DrawingText refuses drawing & keeps words
    {
        const std::string withMissing = std::string("ok ") + "\xcd\xb8" + " end";
        const auto d = makeDrawing({makeText(withMissing, 10, 10, 12)});
        ASSERT_TRUE(d);
        const auto json = xoj::drawing::toJson(*d, "fallback text");
        ASSERT_TRUE(json) << json.problem;
        const auto back = xoj::drawing::fromJson(json.bytes);
        EXPECT_FALSE(back.drawing) << "missing glyph must fall back to picture";
        EXPECT_TRUE(back.hasWords);
        EXPECT_EQ(back.words, "fallback text");
    }

    // Arabic, Thai, and mixed LTR+RTL / RTL+LTR lines
    struct ScriptCase {
        const char* name;
        const char* text;
        double wrap;
        bool expectRtlFirst;
    };
    const ScriptCase cases[] = {
            {"Arabic", "مرحبا بالعالم هذا نص عربي للاختبار", 110, true},
            {"Arabic starting with PDF on wrap", "مرحبا بالعالم PDF نص عربي", 85, true},
            {"LTR with Arabic", "Hello مرحبا world عربي test", 110, false},
            {"Thai with above/below marks", "ภาษาไทย ทดสอบสระและวรรณยุกต์ ที่นี่ ก๊อกน้ำ", 110, false},
    };
    for (const auto& c: cases) {
        SCOPED_TRACE(c.name);
        const auto d = makeDrawing({makeText(c.text, 10, 10, 14, c.wrap, "Sans")});
        ASSERT_TRUE(d);
        ASSERT_FALSE(d->items()[0].lines.empty());
        EXPECT_EQ(d->items()[0].lines[0].rtl, c.expectRtlFirst);

        const auto json = xoj::drawing::toJson(*d, c.text);
        ASSERT_TRUE(json) << json.problem;
        // Verify rtl flag is persisted in JSON for RTL lines
        if (c.expectRtlFirst) {
            EXPECT_NE(json.bytes.find("\"rtl\":true"), std::string::npos);
        }

        const auto back = xoj::drawing::fromJson(json.bytes);
        if (systemHasGlyphs(c.text, XojFont("Sans", 14), c.expectRtlFirst)) {
            ASSERT_TRUE(back.drawing) << back.problem;
            EXPECT_EQ(back.drawing->items()[0].text, c.text);
            EXPECT_EQ(render(*d, 180, 2.0), render(*back.drawing, 180, 2.0));
        } else {
            // Minimal CI host lacking this script's font: missing glyph rule must kick in cleanly
            EXPECT_FALSE(back.drawing);
            EXPECT_TRUE(back.hasWords);
            EXPECT_EQ(back.words, c.text);
        }
    }

    // Explicit proof that "rtl":true matters for a line starting with "PDF" in an Arabic paragraph
    if (systemHasGlyphs("PDF نص عربي", XojFont("Sans", 14), true)) {
        const double natRtl = naturalWidthOf("PDF نص عربي", XojFont("Sans", 14), true);
        const std::string rtlJson =
                R"({"items":[{"type":"text","font":["Sans",14],"fill":"#000000ff","lines":[["PDF نص عربي",10,28,)" +
                std::to_string(natRtl) + R"(,{"rtl":true}]]}]})";
        const std::string ltrJson =
                R"({"items":[{"type":"text","font":["Sans",14],"fill":"#000000ff","lines":[["PDF نص عربي",10,28,)" +
                std::to_string(natRtl) + R"(]]}]})";
        const auto rtlRes = xoj::drawing::fromJson(rtlJson);
        const auto ltrRes = xoj::drawing::fromJson(ltrJson);
        ASSERT_TRUE(rtlRes.drawing) << rtlRes.problem;
        ASSERT_TRUE(ltrRes.drawing) << ltrRes.problem;
        EXPECT_TRUE(rtlRes.drawing->items()[0].lines[0].rtl);
        EXPECT_FALSE(ltrRes.drawing->items()[0].lines[0].rtl);
        EXPECT_GT(differingPixels(render(*rtlRes.drawing, 160, 2.0), render(*ltrRes.drawing, 160, 2.0)), 0U)
                << "stored rtl direction must change layout of a mixed-direction line starting with PDF";
    }
}

TEST(DrawingText, stretchThreshold07And14AndHalfALetter) {
    const XojFont font("Sans", 12);
    const auto makeLineJson = [&](std::string_view text, double storedWidth, double fontSize = 12.0) {
        return std::string(R"({"items":[{"type":"text","font":["Sans",)") + std::to_string(fontSize) +
               R"(],"fill":"#000000ff","lines":[[")" + std::string(text) + R"(",10,24,)" + std::to_string(storedWidth) +
               R"(]]}],"words":"w"})";
    };

    // Long line: delta easily exceeds 0.5 * fontSize (6 pt), so [0.7, 1.4] decides
    const std::string sentence = "Ask before the exam: only page 12";
    const double natLong = naturalWidthOf(sentence, font);
    ASSERT_GT(natLong, 80.0);
    EXPECT_TRUE(xoj::drawing::fromJson(makeLineJson(sentence, natLong * 0.71)).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(makeLineJson(sentence, natLong * 1.39)).drawing);

    const auto tooNarrow = xoj::drawing::fromJson(makeLineJson(sentence, natLong * 0.69));
    EXPECT_FALSE(tooNarrow.drawing);
    EXPECT_TRUE(tooNarrow.hasWords);
    EXPECT_EQ(tooNarrow.words, "w");

    const auto tooWide = xoj::drawing::fromJson(makeLineJson(sentence, natLong * 1.41));
    EXPECT_FALSE(tooWide.drawing);
    EXPECT_TRUE(tooWide.hasWords);
    EXPECT_EQ(tooWide.words, "w");

    // Short label ("I"): factor outside [0.7, 1.4] is STILL accepted when |stored - nat| <= 0.5 * fontSize (6 pt)
    const double natShort = naturalWidthOf("I", font);
    ASSERT_GT(natShort, 0.5);
    ASSERT_LT(natShort, 12.0);
    EXPECT_TRUE(xoj::drawing::fromJson(makeLineJson("I", natShort * 0.55)).drawing)
            << "short label shrunk to 0.55x within half a letter";
    EXPECT_TRUE(xoj::drawing::fromJson(makeLineJson("I", natShort + 0.45 * 12.0)).drawing)
            << "short label stretched within half a letter";
    // Short label stretched by MORE than half a letter AND outside [0.7, 1.4] is refused
    EXPECT_FALSE(xoj::drawing::fromJson(makeLineJson("I", std::max(natShort * 1.5, natShort + 0.6 * 12.0))).drawing);
    // Visible text with stored width 0 is refused
    EXPECT_FALSE(xoj::drawing::fromJson(makeLineJson("I", 0.0)).drawing);

    // Cross-font portability using fonts guaranteed on Linux and Windows (Sans, Serif, Monospace, Excalifont)
    const auto d = makeDrawing({makeText("Ask before the exam", 10, 10, 12, 0, "Sans")});
    ASSERT_TRUE(d);
    const auto baseJson = xoj::drawing::toJson(*d, "Ask before the exam");
    ASSERT_TRUE(baseJson);
    for (const char* otherFont: {"Serif", "Excalifont"}) {
        std::string swapped = baseJson.bytes;
        const size_t pos = swapped.find("\"Sans\"");
        ASSERT_NE(pos, std::string::npos);
        swapped.replace(pos, 6, std::string("\"") + otherFont + "\"");
        const auto res = xoj::drawing::fromJson(swapped);
        // Should either be accepted cleanly or cleanly refused if font width differs >40%
        if (!res.drawing) {
            EXPECT_TRUE(res.hasWords);
            EXPECT_EQ(res.words, "Ask before the exam");
        }
    }
}

TEST(DrawingText, randomDrawingsRoundTripSamePixels) {
    const auto imgA = makePng(8, 6, 220, 40, 40);
    const auto imgB = makePng(6, 8, 40, 180, 90);
    static constexpr const char* WORDS[] = {"hello", "two words\nline two", "a\n\nb", "  padded  ", "123.45"};
    static constexpr const char* FONTS[] = {"Sans", "Serif", "Monospace", "Excalifont"};

    std::mt19937 rng(20270102);
    // Coordinates rounded to 0.25pt so 7-digit JSON is exact (tests geometry/paint fidelity without sub-1e-6 edge luck)
    const auto coord = [&](double lo, double hi) {
        const double raw = std::uniform_real_distribution<double>(lo, hi)(rng);
        return std::round(raw * 4.0) / 4.0;
    };
    const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    const auto color = [&]() -> std::optional<Color> {
        if (pick(4) == 0) {
            return std::nullopt;
        }
        return Color{static_cast<uint8_t>(pick(256)), static_cast<uint8_t>(pick(256)), static_cast<uint8_t>(pick(256)),
                     static_cast<uint8_t>(pick(3) ? 255 : 140)};
    };

    int exactSeeds = 0;
    for (int seed = 0; seed < 80; ++seed) {
        SCOPED_TRACE(seed);
        std::vector<DrawingItem> items;
        bool hasText = false;
        const int count = 1 + pick(8);
        for (int i = 0; i < count; ++i) {
            DrawingItem item;
            if (pick(3) == 0) {
                item.id = "id-" + std::to_string(i);
            }
            if (pick(3) == 0) {
                auto place = std::make_shared<DrawingPlace>();
                cairo_matrix_translate(&place->matrix, coord(-10, 30), coord(-10, 30));
                if (pick(2) == 0) {
                    cairo_matrix_scale(&place->matrix, 0.5 + 0.25 * pick(5), 0.5 + 0.25 * pick(5));
                }
                if (pick(3) == 0) {
                    // Quarter-turn rotations (exact 0/1/-1 sin/cos so 7-digit JSON stays pixel-exact)
                    constexpr double PI_HALF = 1.5707963267948966;
                    cairo_matrix_rotate(&place->matrix, PI_HALF * (1 + pick(3)));
                }
                if (pick(2) == 0) {
                    place->clips.push_back({place->matrix, {0, 0, coord(20, 120), coord(20, 120)}});
                    if (pick(3) == 0) {
                        place->clips.push_back(
                                {{1, 0, 0, 1, 0, 0}, {coord(0, 30), coord(0, 30), coord(60, 150), coord(60, 150)}});
                    }
                }
                item.place = place;
            }

            switch (pick(4)) {
                case 0: {
                    item.type = DrawingItem::Type::Path;
                    item.path.push_back(PathStep::move(coord(10, 140), coord(10, 140)));
                    for (int s = 1 + pick(5); s > 0; --s) {
                        switch (pick(4)) {
                            case 0:
                                item.path.push_back(PathStep::curve({coord(10, 140), coord(10, 140)},
                                                                    {coord(10, 140), coord(10, 140)}, coord(10, 140),
                                                                    coord(10, 140)));
                                break;
                            case 1:
                                item.path.push_back(PathStep::close());
                                item.path.push_back(PathStep::move(coord(10, 140), coord(10, 140)));
                                break;
                            default:
                                item.path.push_back(PathStep::line(coord(10, 140), coord(10, 140)));
                                break;
                        }
                    }
                    item.stroke = color();
                    item.width = 0.5 + 0.5 * pick(10);
                    if (pick(4) == 0) {
                        auto g = std::make_shared<DrawingGradient>();
                        g->radial = (pick(2) == 0);
                        g->from = {coord(10, 120), coord(10, 120)};
                        g->to = {coord(10, 120), coord(10, 120)};
                        g->radius = coord(5, 60);
                        g->stops = {{0.0, RED}, {0.5, GREEN}, {1.0, BLUE}};
                        item.gradient = g;
                    } else {
                        item.fill = color();
                    }
                    break;
                }
                case 1:
                    item.type = DrawingItem::Type::Ellipse;
                    item.box = {coord(10, 120), coord(10, 120), coord(1, 50), coord(1, 50)};
                    item.stroke = color();
                    if (pick(5) == 0) {
                        auto g = std::make_shared<DrawingGradient>();
                        g->radial = (pick(2) == 0);
                        g->from = {coord(10, 120), coord(10, 120)};
                        g->to = {coord(10, 120), coord(10, 120)};
                        g->radius = coord(5, 50);
                        g->stops = {{0.0, RED}, {1.0, BLUE}};
                        item.gradient = g;
                    } else {
                        item.fill = color();
                    }
                    item.width = 0.5 + 0.5 * pick(8);
                    break;
                case 2:
                    hasText = true;
                    item.type = DrawingItem::Type::Text;
                    item.text = WORDS[pick(5)];
                    item.box = {coord(10, 100), coord(10, 100), pick(2) ? 0.0 : coord(30, 80), 0};
                    item.font = XojFont(FONTS[pick(4)], 8 + 2 * pick(6));
                    item.fill = Color{static_cast<uint8_t>(pick(200)), static_cast<uint8_t>(pick(200)),
                                      static_cast<uint8_t>(pick(200)), 255};
                    item.anchorX = 0.5 * pick(3);
                    item.anchorY = 0.5 * pick(3);
                    break;
                default:
                    item.type = DrawingItem::Type::Image;
                    item.image = pick(2) ? imgA : imgB;
                    item.box = {coord(10, 120), coord(10, 120), coord(4, 40), coord(4, 40)};
                    break;
            }
            items.push_back(std::move(item));
        }

        const auto drawing = makeDrawing(std::move(items));
        ASSERT_TRUE(drawing);
        const auto json1 = xoj::drawing::toJson(*drawing, "roundtrip");
        ASSERT_TRUE(json1) << json1.problem;
        const auto packed = xoj::drawing::pack(*drawing, "roundtrip");
        ASSERT_TRUE(packed) << packed.problem;
        const auto back = xoj::drawing::unpack(packed.bytes);
        ASSERT_TRUE(back.drawing) << back.problem;
        EXPECT_EQ(back.words, "roundtrip");
        ASSERT_EQ(back.drawing->items().size(), drawing->items().size());
        for (size_t i = 0; i < drawing->items().size(); ++i) {
            const auto& origItem = drawing->items()[i];
            const auto& backItem = back.drawing->items()[i];
            EXPECT_EQ(backItem.id, origItem.id);
            ASSERT_EQ(backItem.lines.size(), origItem.lines.size());
            for (size_t k = 0; k < origItem.lines.size(); ++k) {
                EXPECT_EQ(backItem.lines[k].text, origItem.lines[k].text);
                EXPECT_EQ(backItem.lines[k].rtl, origItem.lines[k].rtl);
                EXPECT_NEAR(backItem.lines[k].x, origItem.lines[k].x, 1e-4);
                EXPECT_NEAR(backItem.lines[k].y, origItem.lines[k].y, 1e-4);
                EXPECT_NEAR(backItem.lines[k].width, origItem.lines[k].width, 1e-4);
            }
        }
        const auto origPixels = render(*drawing, 200, 1.5);
        const auto backPixels = render(*back.drawing, 200, 1.5);
        const size_t diffs = differingPixels(origPixels, backPixels, 0);
        if (diffs == 0) {
            ++exactSeeds;
        }
        if (!hasText) {
            // Non-text geometry has exact 0.25pt coordinates: must be bit-for-bit identical
            EXPECT_EQ(diffs, 0U);
        } else if (diffs > 0) {
            // 7-digit JSON rounds 1/1024pt Pango baselines by up to ~5e-7pt, which can occasionally cross Cairo's
            // 1/4-pixel subpixel glyph quantization boundary; 3x3 averaged channels stay close (no missing/moved ink)
            EXPECT_LE(maxBlurredChannelDiff(origPixels, backPixels, 300), 30);
        }
        // Second round-trip is already at 7-digit precision: must be byte-for-byte and pixel-for-pixel identical
        const auto json2 = xoj::drawing::toJson(*back.drawing, "roundtrip");
        ASSERT_TRUE(json2) << json2.problem;
        EXPECT_EQ(json2.bytes, json1.bytes);
        const auto packed2 = xoj::drawing::pack(*back.drawing, "roundtrip");
        ASSERT_TRUE(packed2) << packed2.problem;
        const auto back2 = xoj::drawing::unpack(packed2.bytes);
        ASSERT_TRUE(back2.drawing) << back2.problem;
        EXPECT_EQ(differingPixels(backPixels, render(*back2.drawing, 200, 1.5), 0), 0U);
    }
    EXPECT_GE(exactSeeds, 70);
}

TEST(DrawingText, highCompressionRatioLegalDrawingIsAccepted) {
    // 1000 identical short labels pack > 200:1 and must still succeed (no compression-ratio rejection)
    std::vector<DrawingItem> items;
    items.reserve(1000);
    for (int i = 0; i < 1000; ++i) {
        items.push_back(makeText("ok", 10, 10, 12));
    }
    const auto d = makeDrawing(std::move(items));
    ASSERT_TRUE(d);
    const auto json = xoj::drawing::toJson(*d);
    ASSERT_TRUE(json) << json.problem;
    const auto packed = xoj::drawing::pack(*d);
    ASSERT_TRUE(packed) << packed.problem;
    EXPECT_GT(json.bytes.size() / std::max<size_t>(1, packed.bytes.size()), 100U);
    const auto back = xoj::drawing::unpack(packed.bytes);
    ASSERT_TRUE(back.drawing) << back.problem;
    EXPECT_EQ(back.drawing->items().size(), 1000U);
}

TEST(DrawingText, limitItems) {
    DrawingItem dot;
    dot.type = DrawingItem::Type::Ellipse;
    dot.box = {0, 0, 1, 1};
    const auto atLimit = makeDrawing(std::vector<DrawingItem>(1000, dot));
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    const auto overLimit = makeDrawing(std::vector<DrawingItem>(1001, dot), Drawing::AREA_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.items = 2000;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitPathSteps) {
    std::vector<PathStep> steps{PathStep::move(0, 0)};
    steps.resize(4000, PathStep::line(1, 1));
    DrawingItem p;
    p.type = DrawingItem::Type::Path;
    p.path = steps;
    p.stroke = RED;
    const auto atLimit = makeDrawing({p});
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    p.path.push_back(PathStep::line(2, 2));
    const auto overLimit = makeDrawing({p}, Drawing::AREA_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.steps = 5000;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitGradients) {
    auto g = std::make_shared<DrawingGradient>();
    g->to = {10, 0};
    g->stops = {{0, RED}, {1, BLUE}};
    DrawingItem item = makeRect(0, 0, 10, 10, {}, {});
    item.gradient = g;
    const auto atLimit = makeDrawing(std::vector<DrawingItem>(40, item));
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    const auto overLimit = makeDrawing(std::vector<DrawingItem>(41, item), Drawing::AREA_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.gradients = 50;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitTextBytes) {
    const auto atLimit = makeDrawing({makeText(std::string(10'000, 'a'), 0, 0, 1, 100)});
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit, std::string(10'000, 'w'));
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    // Over 10,000 bytes in words
    EXPECT_FALSE(xoj::drawing::toJson(*atLimit, std::string(10'001, 'w')));
    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.textBytes = 20'000;
    const auto overWords = xoj::drawing::toJson(*atLimit, std::string(10'001, 'w'), relaxed);
    ASSERT_TRUE(overWords);
    EXPECT_FALSE(xoj::drawing::fromJson(overWords.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overWords.bytes, relaxed).drawing);

    // Over 10,000 bytes in text lines (writer & reader)
    const auto overLines = makeDrawing({makeText(std::string(10'001, 'a'), 0, 0, 1, 100)}, relaxed.drawing);
    ASSERT_TRUE(overLines);
    EXPECT_FALSE(xoj::drawing::toJson(*overLines));
    const auto overLinesJson = xoj::drawing::toJson(*overLines, {}, relaxed);
    ASSERT_TRUE(overLinesJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overLinesJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overLinesJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitTextLines) {
    const auto atLimit = makeDrawing({makeText(std::string(2000, '\n'), 0, 0, 1)});
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    const auto overLimit = makeDrawing({makeText(std::string(2001, '\n'), 0, 0, 1)}, Drawing::PREVIEW_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.textLines = 3000;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitImageBytes) {
    const auto basePng = makePng(8, 8);
    const size_t padAt = (1U << 20) - basePng->size() - 12;
    const auto exact1MiB =
            std::make_shared<const std::string>(*xoj::png::insertChunk(*basePng, "tEXt", std::string(padAt, 'x')));
    ASSERT_EQ(exact1MiB->size(), 1U << 20);
    DrawingItem imgItem;
    imgItem.type = DrawingItem::Type::Image;
    imgItem.image = exact1MiB;
    imgItem.box = {0, 0, 10, 10};
    const auto atLimit = makeDrawing({imgItem});
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    const auto over1MiB =
            std::make_shared<const std::string>(*xoj::png::insertChunk(*basePng, "tEXt", std::string(padAt + 1, 'x')));
    ASSERT_EQ(over1MiB->size(), (1U << 20) + 1);
    imgItem.image = over1MiB;
    const auto overLimit = makeDrawing({imgItem}, Drawing::PREVIEW_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.imageBytes = 2U << 20;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitImagePixels) {
    const auto okPng = makePng(2048, 2048);  // 4,194,304 pixels == 4 Mi
    DrawingItem imgItem;
    imgItem.type = DrawingItem::Type::Image;
    imgItem.image = okPng;
    imgItem.box = {0, 0, 10, 10};
    const auto atLimit = makeDrawing({imgItem});
    ASSERT_TRUE(atLimit);
    const auto ok = xoj::drawing::toJson(*atLimit);
    ASSERT_TRUE(ok) << ok.problem;
    EXPECT_TRUE(xoj::drawing::fromJson(ok.bytes).drawing);

    DrawingItem img2 = imgItem;
    img2.image = makePng(10, 10, 10, 20, 30);
    const auto overLimit = makeDrawing({imgItem, img2}, Drawing::PREVIEW_LIMITS);
    ASSERT_TRUE(overLimit);
    EXPECT_FALSE(xoj::drawing::toJson(*overLimit));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.drawing.imagePixels = 8U << 20;
    const auto overJson = xoj::drawing::toJson(*overLimit, {}, relaxed);
    ASSERT_TRUE(overJson);
    EXPECT_FALSE(xoj::drawing::fromJson(overJson.bytes).drawing);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitJsonValues) {
    // 500 items each with 8 clips (10 numbers per clip) => ~45,000 JSON values > 40,000
    auto place = std::make_shared<DrawingPlace>();
    for (int c = 0; c < 8; ++c) {
        place->clips.push_back({{1, 0, 0, 1, 0, 0}, {0, 0, 10, 10}});
    }
    DrawingItem item = makeRect(0, 0, 10, 10, {}, RED);
    item.place = place;
    const auto overValues = makeDrawing(std::vector<DrawingItem>(500, item));
    ASSERT_TRUE(overValues);
    EXPECT_FALSE(xoj::drawing::toJson(*overValues));

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.maxJsonValues = 100'000;
    const auto overJson = xoj::drawing::toJson(*overValues, {}, relaxed);
    ASSERT_TRUE(overJson);
    const auto readBack = xoj::drawing::fromJson(overJson.bytes);
    EXPECT_FALSE(readBack.drawing);
    EXPECT_EQ(readBack.jsonValues, 40'000U);
    EXPECT_TRUE(xoj::drawing::fromJson(overJson.bytes, relaxed).drawing);
}

TEST(DrawingText, limitJsonBytes) {
    std::string huge = R"({"items":[],"_pad":")";
    huge.append((2U << 20) + 16, 'x');
    huge += "\"}";
    EXPECT_FALSE(xoj::drawing::fromJson(huge).drawing);
    const std::string packedHuge = zlibPackRaw(huge);
    const auto unpacked = xoj::drawing::unpack(packedHuge);
    EXPECT_FALSE(unpacked.drawing);
    EXPECT_NE(unpacked.problem.find("larger than"), std::string::npos);

    xoj::drawing::Limits relaxed = xoj::drawing::DEFAULT_LIMITS;
    relaxed.maxJsonBytes = 4U << 20;
    EXPECT_TRUE(xoj::drawing::unpack(packedHuge, relaxed).drawing);
}

TEST(DrawingText, packedBombStopsAtTheLimitFast) {
    // 64 MiB of zeros packed with zlib (~65 KB compressed) must stop at 2 MiB + 1 byte in milliseconds
    const std::string raw(64U << 20, '\0');
    const std::string bomb = zlibPackRaw(raw);
    ASSERT_LT(bomb.size(), 100'000U);

    const auto start = std::chrono::steady_clock::now();
    const auto res = xoj::drawing::unpack(bomb);
    const auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_FALSE(res.drawing);
    EXPECT_FALSE(res.hasWords);
    EXPECT_LE(res.unpackedBytes, (2U << 20) + 16384U);
    EXPECT_LT(elapsed, std::chrono::seconds(2));

    // Also through a PNG xoDW chunk
    const auto png = makePng(4, 4);
    const auto pngBomb = xoj::png::insertChunk(*png, xoj::drawing::CHUNK_NAME, bomb);
    ASSERT_TRUE(pngBomb.has_value());
    const auto pngRes = xoj::drawing::readFromPng(*pngBomb);
    EXPECT_FALSE(pngRes.drawing);

    // 2 MiB of "0," packed: stops at 40,000 JSON values quickly
    std::string valueFlood = "{\"items\":[";
    while (valueFlood.size() + 4 < (2U << 20)) {
        valueFlood += "0,";
    }
    valueFlood += "0]}";
    const auto floodStart = std::chrono::steady_clock::now();
    const auto floodRes = xoj::drawing::unpack(zlibPackRaw(valueFlood));
    const auto floodElapsed = std::chrono::steady_clock::now() - floodStart;
    EXPECT_FALSE(floodRes.drawing);
    EXPECT_EQ(floodRes.jsonValues, 40'000U);
    EXPECT_LT(floodElapsed, std::chrono::seconds(2));
}

TEST(DrawingText, cutAndRandomBytesNeverCrash) {
    const auto d = makeDrawing({makeRect(0, 0, 50, 40, RED, PAPER, 2), makeText("hello world", 5, 5, 12, 40)});
    ASSERT_TRUE(d);
    const auto json = xoj::drawing::toJson(*d, "hello world");
    ASSERT_TRUE(json);
    const auto packed = xoj::drawing::pack(*d, "hello world");
    ASSERT_TRUE(packed);
    const auto png = makePng(16, 16);
    std::string problem;
    const auto fullPng = xoj::drawing::writeIntoPng(*png, *d, "hello world", problem);
    ASSERT_TRUE(fullPng.has_value()) << problem;

    // Cut at every prefix length (exact heap buffers so AddressSanitizer catches over-reads)
    for (size_t n = 0; n < json.bytes.size(); ++n) {
        const std::vector<char> exact(json.bytes.begin(), json.bytes.begin() + static_cast<std::ptrdiff_t>(n));
        EXPECT_FALSE(xoj::drawing::fromJson(std::string_view(exact.data(), exact.size())).drawing) << n;
    }
    for (size_t n = 0; n < packed.bytes.size(); ++n) {
        const std::vector<char> exact(packed.bytes.begin(), packed.bytes.begin() + static_cast<std::ptrdiff_t>(n));
        EXPECT_FALSE(xoj::drawing::unpack(std::string_view(exact.data(), exact.size())).drawing) << n;
    }
    for (size_t n = 0; n < fullPng->size(); ++n) {
        const std::vector<char> exact(fullPng->begin(), fullPng->begin() + static_cast<std::ptrdiff_t>(n));
        EXPECT_FALSE(xoj::drawing::readFromPng(std::string_view(exact.data(), exact.size())).drawing) << n;
    }

    // Mutated JSON, mutated packed bytes, and pure random bytes
    std::mt19937 rng(20270102);
    for (int i = 0; i < 2000; ++i) {
        std::string buf;
        if (i % 3 == 0) {
            buf = json.bytes;
            for (int f = 1 + static_cast<int>(rng() % 6); f > 0; --f) {
                buf[rng() % buf.size()] = static_cast<char>(rng() & 0xffU);
            }
            const std::vector<char> exact(buf.begin(), buf.end());
            (void)xoj::drawing::fromJson(std::string_view(exact.data(), exact.size()));
        } else if (i % 3 == 1) {
            buf = packed.bytes;
            for (int f = 1 + static_cast<int>(rng() % 6); f > 0; --f) {
                buf[rng() % buf.size()] = static_cast<char>(rng() & 0xffU);
            }
            const std::vector<char> exact(buf.begin(), buf.end());
            (void)xoj::drawing::unpack(std::string_view(exact.data(), exact.size()));
        } else {
            buf.resize(rng() % 256);
            for (char& c: buf) {
                c = static_cast<char>(rng() & 0xffU);
            }
            const std::vector<char> exact(buf.begin(), buf.end());
            const std::string_view view(exact.data(), exact.size());
            (void)xoj::drawing::fromJson(view);
            (void)xoj::drawing::unpack(view);
            (void)xoj::drawing::readFromPng(view);
        }
    }
}
