/*
 * Xournal++
 *
 * What a page pattern does: how it is drawn, where the pen snaps to, its name in the files and in the export for
 * Xournal. The pictures and the snapped points are in test/files/page-patterns; XOPP_WRITE_GOLDEN=1 writes them anew.
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "control/settings/PageTemplateSettings.h"
#include "control/settings/Settings.h"
#include "control/tools/SnapToGridInputHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "util/Color.h"
#include "util/OutputStream.h"
#include "util/raii/CairoWrappers.h"
#include "view/background/BackgroundView.h"
#include "view/background/PagePattern.h"

#include "HexDotsPattern.h"
#include "PagePatternPages.h"
#include "TempDir.h"
#include "filesystem.h"

namespace {

using xoj::test::documentWithPaper;
using xoj::test::PATTERN_PAGE_HEIGHT;
using xoj::test::PATTERN_PAGE_WIDTH;

const std::vector<std::string> STYLES = {"plain", "ruled",  "lined",     "staves",
                                         "graph", "dotted", "isodotted", "isograph"};

bool writeGolden() { return std::getenv("XOPP_WRITE_GOLDEN") != nullptr; }

fs::path goldenFile(const std::string& name) { return fs::path(GET_TESTFILE(u8"page-patterns")) / name; }

// ---- Pictures

struct Picture {
    std::string name;
    std::string style;
    std::string config = "";
    std::string color = "#ffffffff";
    double zoom = 1.0;
    double lineWidthFactor = 1.0;
    bool preview = false;  ///< as CreatePreviewImage draws it: half the size, lines twice as thick, on white
};

std::vector<Picture> pictures() {
    std::vector<Picture> res;
    for (const auto& style: STYLES) {
        res.push_back({style + "-default", style});
        res.push_back({style + "-zoom", style, "", "#ffffffff", 0.73});
        res.push_back({style + "-preview", style, "", "#ffffffff", 0.5, 2.0, true});
    }
    res.push_back({"ruled-config", "ruled", "r1=31,lw=1.5,f1=c03030"});
    res.push_back({"ruled-dark", "ruled", "r1=31,af1=40e040", "#202020ff"});
    res.push_back({"lined-config", "lined", "m1=40,f2=008000,r1=19"});
    res.push_back({"lined-margin-right", "lined", "m1=-40,af2=e0e040", "#101040ff"});
    res.push_back({"staves-config", "staves", "lw=1.5,f1=2040c0"});
    res.push_back({"graph-margin", "graph", "m1=40,rm=1"});
    res.push_back({"graph-bold", "graph", "m1=20,rm=1,bli=5,blw=2,r1=11"});
    res.push_back({"graph-config", "graph", "r1=23,lw=1,f1=a000a0"});
    res.push_back({"dotted-config", "dotted", "r1=20,lw=4,f1=000000"});
    res.push_back({"isodotted-config", "isodotted", "r1=25,lw=3"});
    res.push_back({"isograph-config", "isograph", "r1=25,lw=0.8,f1=008080"});
    res.push_back({"plain-colour", "plain", "", "#f0e0c0ff"});
    res.push_back({"unknown-style", "hexgrid", "r1=25,f1=000000", "#f0e0c0ff"});
    return res;
}

xoj::util::CairoSurfaceSPtr render(const Picture& p, const fs::path& folder) {
    const auto doc = documentWithPaper(folder, p.style, p.config, p.color);
    const auto page = doc->getPage(0);
    const int width = static_cast<int>(std::ceil(PATTERN_PAGE_WIDTH * p.zoom));
    const int height = static_cast<int>(std::ceil(PATTERN_PAGE_HEIGHT * p.zoom));
    xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height),
                                        xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_scale(cr.get(), p.zoom, p.zoom);
    if (p.preview) {
        xoj::view::BackgroundView::drawRuled(cr.get(), PATTERN_PAGE_WIDTH, PATTERN_PAGE_HEIGHT, Colors::white,
                                             page->getBackgroundType(), p.lineWidthFactor);
    } else {
        xoj::view::BackgroundView::drawForPage(cr.get(), page, xoj::view::BACKGROUND_WITHOUT_PDF);
    }
    cairo_surface_flush(surface.get());
    return surface;
}

/// Largest difference of one channel; -1 if the sizes differ
int difference(cairo_surface_t* a, cairo_surface_t* b) {
    const int w = cairo_image_surface_get_width(a);
    const int h = cairo_image_surface_get_height(a);
    if (w != cairo_image_surface_get_width(b) || h != cairo_image_surface_get_height(b)) {
        return -1;
    }
    int res = 0;
    for (int y = 0; y < h; ++y) {
        const unsigned char* ra = cairo_image_surface_get_data(a) + y * cairo_image_surface_get_stride(a);
        const unsigned char* rb = cairo_image_surface_get_data(b) + y * cairo_image_surface_get_stride(b);
        for (int x = 0; x < w * 4; ++x) {
            res = std::max(res, std::abs(ra[x] - rb[x]));
        }
    }
    return res;
}

TEST(PagePattern, isDrawnAsBefore) {
    const xoj::test::TempDir tmp;
    for (const Picture& p: pictures()) {
        SCOPED_TRACE(p.name);
        const auto got = render(p, tmp.path());
        const fs::path file = goldenFile(p.name + ".png");
        if (writeGolden()) {
            ASSERT_EQ(cairo_surface_write_to_png(got.get(), file.string().c_str()), CAIRO_STATUS_SUCCESS);
            continue;
        }
        xoj::util::CairoSurfaceSPtr expected(cairo_image_surface_create_from_png(file.string().c_str()),
                                             xoj::util::adopt);
        ASSERT_EQ(cairo_surface_status(expected.get()), CAIRO_STATUS_SUCCESS) << file;
        // PNG has no unused alpha: compare in one format
        xoj::util::CairoSurfaceSPtr same(
                cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cairo_image_surface_get_width(expected.get()),
                                           cairo_image_surface_get_height(expected.get())),
                xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(same.get()), xoj::util::adopt);
        cairo_set_source_surface(cr.get(), expected.get(), 0, 0);
        cairo_paint(cr.get());
        cairo_surface_flush(same.get());

        const int diff = difference(got.get(), same.get());
        if (diff < 0 || diff > 4) {
            const fs::path out = fs::path(PROJECT_BINARY_DIR) / ("xoj-golden-" + p.name + ".png");
            cairo_surface_write_to_png(got.get(), out.string().c_str());
            ADD_FAILURE() << "differs by " << diff << " from " << file << ", written to " << out;
        }
    }
}

// ---- Snapping

std::string number(double d) {
    char str[32];
    std::snprintf(str, sizeof(str), "%.5f", d);
    return str;
}

TEST(PagePattern, snapsAsBefore) {
    const xoj::test::TempDir tmp;
    Settings settings(tmp.path() / "settings.xml");
    settings.setSnapGridSize(14.17);
    settings.setSnapGridTolerance(0.5);

    struct Paper {
        std::string style;
        std::string config = "";
    };
    std::vector<Paper> papers;
    for (const auto& style: STYLES) {
        papers.push_back({style});
    }
    papers.push_back({"isodotted", "r1=25"});
    papers.push_back({"isograph", "r1=25"});
    papers.push_back({"ruled", "r1=31"});
    papers.push_back({"graph", "r1=23,m1=40,rm=1"});
    papers.push_back({"hexgrid", "r1=25"});

    // Near the corner, a crossing near the middle, between crossings, and places near the header of ruled paper
    const std::vector<Point> points = {{1, 1},     {13, 15},   {99.5, 120}, {101, 113}, {57, 81},
                                       {44.6, 93}, {186, 226}, {20, 30},    {106, 124}};

    std::ostringstream got;
    for (const auto& paper: papers) {
        const auto doc = documentWithPaper(tmp.path(), paper.style, paper.config);
        for (const bool on: {true, false}) {
            settings.setSnapGrid(on);
            SnapToGridInputHandler snap(&settings);
            snap.setPageRef(doc->getPage(0));
            for (const bool alt: {false, true}) {
                got << paper.style << ' ' << paper.config << " grid=" << on << " alt=" << alt << ':';
                for (const Point& p: points) {
                    const Point q = snap.snapToGrid(p, alt);
                    got << " (" << number(q.x) << ',' << number(q.y) << ")[" << number(snap.snapHorizontally(p.x, alt))
                        << ',' << number(snap.snapVertically(p.y, alt)) << ']';
                }
                got << '\n';
            }
        }
    }

    const fs::path file = goldenFile("snapping.txt");
    if (writeGolden()) {
        std::ofstream(file, std::ios::binary) << got.str();
        return;
    }
    std::ifstream in(file, std::ios::binary);
    std::ostringstream expected;
    expected << in.rdbuf();
    EXPECT_EQ(got.str(), expected.str());
}

// ---- Files

struct StringOutput: OutputStream {
    std::string data;
    using OutputStream::write;
    void write(const char* d, size_t n) override { data.append(d, n); }
    void close() override {}
};

/// The <background> tag of the first page, written by the handler
template <class Handler>
std::string backgroundTag(const Document& doc, const fs::path& folder) {
    Handler handler;
    handler.prepareSave(&doc, folder / "out.xopp");
    StringOutput out;
    handler.saveTo(&out);
    std::smatch match;
    if (!std::regex_search(out.data, match, std::regex("<background [^>]*>"))) {
        return "no background";
    }
    return match.str();
}

std::string attribute(const std::string& tag, const std::string& name) {
    std::smatch match;
    return std::regex_search(tag, match, std::regex(name + "=\"([^\"]*)\"")) ? match[1].str() : "(none)";
}

TEST(PagePattern, namesInFilesAndBack) {
    const xoj::test::TempDir tmp;
    for (const std::string& style: STYLES) {
        SCOPED_TRACE(style);
        const auto doc = documentWithPaper(tmp.path(), style, "r1=20");
        const auto tag = backgroundTag<SaveHandler>(*doc, tmp.path());
        EXPECT_EQ(attribute(tag, "style"), style);
        EXPECT_EQ(attribute(tag, "config"), "r1=20");
    }
}

TEST(PagePattern, copyWrittenByMistakeStandsForPlain) {
    const xoj::test::TempDir tmp;
    const auto doc = documentWithPaper(tmp.path(), ":copy");
    EXPECT_EQ(attribute(backgroundTag<SaveHandler>(*doc, tmp.path()), "style"), "plain");
}

TEST(PagePattern, anUnknownStyleIsKeptWithItsConfig) {
    const xoj::test::TempDir tmp;
    const auto doc = documentWithPaper(tmp.path(), "my-plugin:hexagons", "r1=9,dots=true");
    const auto tag = backgroundTag<SaveHandler>(*doc, tmp.path());
    EXPECT_EQ(attribute(tag, "style"), "my-plugin:hexagons");
    EXPECT_EQ(attribute(tag, "config"), "r1=9,dots=true");

    const auto plain = documentWithPaper(tmp.path(), "plain", "r1=9,dots=true");
    EXPECT_NE(doc->getPage(0)->getBackgroundType(), plain->getPage(0)->getBackgroundType());
    EXPECT_FALSE(doc->getPage(0)->getBackgroundType().isSpecial());
}

TEST(PagePattern, theExportForXournalKeepsWhatXournalKnows) {
    const xoj::test::TempDir tmp;
    std::vector<std::string> styles = STYLES;
    styles.emplace_back("hexgrid");
    for (const std::string& style: styles) {
        SCOPED_TRACE(style);
        const bool known = style == "plain" || style == "ruled" || style == "lined" || style == "graph";
        const auto doc = documentWithPaper(tmp.path(), style, "r1=20");
        const auto tag = backgroundTag<XojExportHandler>(*doc, tmp.path());
        EXPECT_EQ(attribute(tag, "style"), known ? style : "plain");
        EXPECT_EQ(attribute(tag, "config"), "(none)");
    }
}

// ---- Registration

using xoj::test::HexDotsPattern;
using xoj::test::registerHexDots;

/// The colour of the pixel at this place of the page
uint32_t pixelAt(cairo_surface_t* surface, int x, int y) {
    const auto* row = cairo_image_surface_get_data(surface) + y * cairo_image_surface_get_stride(surface);
    return reinterpret_cast<const uint32_t*>(row)[x];
}

TEST(PagePatternRegistry, aNewPatternIsDrawnSnappedToSavedLoadedAndExported) {
    const xoj::test::TempDir tmp;
    const Picture picture{"hex", HexDotsPattern::ID, "r1=40"};
    const auto doc = documentWithPaper(tmp.path(), HexDotsPattern::ID, "r1=40");

    // Not there: drawn plain, snapped like plain, the name kept
    EXPECT_EQ(pixelAt(render(picture, tmp.path()).get(), 40, 0), 0xffffffffU);
    Settings settings(tmp.path() / "settings.xml");
    settings.setSnapGrid(true);
    settings.setSnapGridSize(14.17);
    settings.setSnapGridTolerance(0.5);
    SnapToGridInputHandler snap(&settings);
    snap.setPageRef(doc->getPage(0));
    EXPECT_DOUBLE_EQ(snap.snapToGrid(Point(15, 29), false).x, 14.17);
    EXPECT_EQ(attribute(backgroundTag<XojExportHandler>(*doc, tmp.path()), "style"), "plain");

    auto registration = registerHexDots();
    ASSERT_TRUE(registration);
    // The same document and the same handler: a pattern which comes later is used at once
    EXPECT_LT(pixelAt(render(picture, tmp.path()).get(), 40, 0), 0xff808080U) << "a dot";
    const Point snapped = snap.snapToGrid(Point(21, 35), false);
    EXPECT_DOUBLE_EQ(snapped.x, 20.0);
    EXPECT_DOUBLE_EQ(snapped.y, std::sqrt(3.0) / 2.0 * 40);
    EXPECT_EQ(attribute(backgroundTag<SaveHandler>(*doc, tmp.path()), "style"), "hexdots");
    EXPECT_EQ(attribute(backgroundTag<SaveHandler>(*doc, tmp.path()), "config"), "r1=40");
    EXPECT_EQ(attribute(backgroundTag<XojExportHandler>(*doc, tmp.path()), "style"), "plain");
    EXPECT_EQ(xoj::view::shownPageStyle(doc->getPage(0)->getBackgroundType()), "hexdots");

    registration.reset();
    EXPECT_EQ(pixelAt(render(picture, tmp.path()).get(), 40, 0), 0xffffffffU);
    EXPECT_EQ(xoj::view::shownPageStyle(doc->getPage(0)->getBackgroundType()), "plain");
}

/// The template for new pages may name the pattern of a plugin which is not loaded (yet)
TEST(PagePatternRegistry, theTemplateForNewPagesKeepsAPatternWhichIsNotThere) {
    PageTemplateSettings model;
    ASSERT_TRUE(model.parse("xoj/template\nbackgroundType=hexdots\nbackgroundTypeConfig=r1=40\n"));
    EXPECT_EQ(model.getBackgroundType(), PageType("hexdots", "r1=40"));
    EXPECT_NE(model.toString().find("backgroundType=hexdots\n"), std::string::npos) << model.toString();

    ASSERT_TRUE(model.parse("xoj/template\nbackgroundType=:copy\n"));
    EXPECT_EQ(model.getBackgroundType().id, "plain");
}

struct NamedPattern: xoj::view::PagePattern {
    explicit NamedPattern(std::string id): patternId(std::move(id)) {}
    std::string_view id() const override { return patternId; }
    std::string name() const override { return patternId; }
    void draw(cairo_t* cr, const xoj::view::PatternArea&, const BackgroundConfig&) const override {
        if (whileDrawing) {
            whileDrawing();
        }
        cairo_paint(cr);
    }
    std::string patternId;
    std::function<void()> whileDrawing;
};

TEST(PagePatternRegistry, namesWhichAFileCannotHoldAreRefused) {
    for (const std::string& id: {std::string(), std::string(":pdf"), std::string(":mine"), std::string("graph"),
                                 std::string("a\nb"), std::string("\xff"), std::string(70000, 'a')}) {
        SCOPED_TRACE(id.substr(0, 20));
        EXPECT_FALSE(xoj::view::registerPagePattern(std::make_shared<NamedPattern>(id)));
    }
    EXPECT_FALSE(xoj::view::registerPagePattern(nullptr));

    const auto first = registerHexDots();
    EXPECT_TRUE(first);
    EXPECT_FALSE(registerHexDots());
    EXPECT_EQ(xoj::view::pagePatterns().back()->id(), "hexdots");
    EXPECT_FALSE(xoj::view::isBuiltinPagePattern("hexdots"));
    EXPECT_TRUE(xoj::view::isBuiltinPagePattern("graph"));
}

TEST(PagePatternRegistry, listenersHearOfWhatComesAndGoes) {
    std::vector<std::string> heard;
    auto listening = xoj::view::listenPagePatterns([&](std::string_view id) { heard.emplace_back(id); });
    registerHexDots().reset();  // the temporary registration is gone at once
    EXPECT_EQ(heard, (std::vector<std::string>{"hexdots", "hexdots"}));
    listening.reset();
    registerHexDots().reset();
    EXPECT_EQ(heard.size(), 2U);
}

TEST(PagePatternRegistry, aPatternRemovedWhileItIsDrawnLivesUntilTheEndOfTheDrawing) {
    const xoj::test::TempDir tmp;
    auto pattern = std::make_shared<NamedPattern>("short-lived");
    const std::weak_ptr<NamedPattern> alive = pattern;
    auto registration = xoj::view::registerPagePattern(pattern);
    ASSERT_TRUE(registration);
    bool wasAlive = false;
    pattern->whileDrawing = [&] {
        // As the UI thread would, while a render thread is in here
        std::thread([&] { registration.reset(); }).join();
        wasAlive = !alive.expired() && !xoj::view::findPagePattern("short-lived");
    };
    pattern.reset();
    render({"gone", "short-lived"}, tmp.path());
    EXPECT_TRUE(wasAlive);
    EXPECT_TRUE(alive.expired());
}

/// Asks for patterns when it goes, as a pattern of a plugin may
struct AsksWhenItGoes: NamedPattern {
    AsksWhenItGoes(std::string id, bool& asked): NamedPattern(std::move(id)), asked(asked) {}
    ~AsksWhenItGoes() override { asked = xoj::view::findPagePattern("graph") != nullptr; }
    bool& asked;
};

TEST(PagePatternRegistry, aRemovedPatternIsDestroyedWithoutTheLock) {
    bool asked = false;
    auto registration = xoj::view::registerPagePattern(std::make_shared<AsksWhenItGoes>("asks", asked));
    ASSERT_TRUE(registration);
    registration.reset();  // Under the lock of the table this never returns
    EXPECT_TRUE(asked);
    // And so for a listener with something which asks when it goes
    bool listenerAsked = false;
    auto held = std::make_shared<AsksWhenItGoes>("held", listenerAsked);
    auto listening = xoj::view::listenPagePatterns([held = std::move(held)](std::string_view) {});
    listening.reset();
    EXPECT_TRUE(listenerAsked);
}

TEST(PagePatternRegistry, patternsAreDrawnWhileOthersComeAndGo) {
    const xoj::test::TempDir tmp;
    const auto graph = documentWithPaper(tmp.path(), "graph");
    const PageType graphType = graph->getPage(0)->getBackgroundType();
    const PageType hexType(HexDotsPattern::ID);
    std::atomic<bool> stop = false;
    std::vector<std::thread> drawers;
    for (int t = 0; t < 4; ++t) {
        drawers.emplace_back([&] {
            xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64),
                                                xoj::util::adopt);
            xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
            while (!stop) {
                xoj::view::BackgroundView::drawRuled(cr.get(), 64, 64, Colors::white, graphType);
                xoj::view::BackgroundView::drawRuled(cr.get(), 64, 64, Colors::white, hexType);
            }
        });
    }
    for (int i = 0; i < 2000; ++i) {
        auto registration = registerHexDots();
        ASSERT_TRUE(registration);
    }
    stop = true;
    for (auto& t: drawers) {
        t.join();
    }
}

}  // namespace
