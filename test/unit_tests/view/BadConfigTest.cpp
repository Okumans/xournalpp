/*
 * Xournal++
 *
 * A file or pagetemplates.ini can say anything in the config of a paper. Whatever it says, the page is drawn, soon, and
 * the pen snaps to what is drawn.
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "control/tools/SnapToGridInputHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "model/BackgroundConfig.h"
#include "model/PageType.h"
#include "model/Point.h"
#include "util/Color.h"
#include "util/OutputStream.h"
#include "util/raii/CairoWrappers.h"
#include "view/background/BackgroundView.h"

#include "PagePatternPages.h"
#include "TempDir.h"

namespace {

constexpr double A4_WIDTH = 595.276;
constexpr double A4_HEIGHT = 841.89;

std::vector<std::string> badConfigs() {
    std::vector<std::string> res;
    for (const char* key: {"r1", "lw", "blw", "m1", "bli", "rm"}) {
        for (const char* value: {"0", "-5", "-12", "1e-300", "0.0001", "1e300", "-1e300", "1e400", "nan", "inf", "-inf",
                                 "abc", "5x", "", "99999999999"}) {
            // The other keys of graph paper, so that the one under test is used
            const std::string others = key == std::string("blw") ? "bli=5," : key == std::string("rm") ? "m1=20," : "";
            res.push_back(others + key + "=" + value);
        }
    }
    // What is worst together: the most lines and dots, the widest
    res.emplace_back("r1=0.0001,lw=1e300");
    res.emplace_back("r1=0.0001,lw=1e300,bli=1,blw=1e300,m1=1e300,rm=1");
    res.emplace_back("r1=1e300,lw=1e300,m1=-1e300");
    res.emplace_back("f1=zzz,f2=,af1=123456789abc,af2=-1");
    return res;
}

class BadConfig: public ::testing::TestWithParam<const char*> {};

/// The whole page, a tile of it at a higher zoom, and a small preview with thicker lines
TEST_P(BadConfig, isDrawnSoon) {
    const PageType base(GetParam());
    for (const std::string& config: badConfigs()) {
        SCOPED_TRACE(config);
        const PageType type(base.id, config);
        for (int how = 0; how < 3; ++how) {
            const int width = how == 0 ? 596 : how == 1 ? 256 : 60;
            const int height = how == 0 ? 842 : how == 1 ? 256 : 85;
            xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height),
                                                xoj::util::adopt);
            xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
            if (how == 1) {
                cairo_scale(cr.get(), 2, 2);
                cairo_translate(cr.get(), -200, -300);
            } else if (how == 2) {
                cairo_scale(cr.get(), 0.1, 0.1);
            }
            const auto start = std::chrono::steady_clock::now();
            xoj::view::BackgroundView::drawRuled(cr.get(), A4_WIDTH, A4_HEIGHT, Colors::white, type,
                                                 how == 2 ? 5.0 : 1.0);
            cairo_surface_flush(surface.get());
            const std::chrono::duration<double> taken = std::chrono::steady_clock::now() - start;
            EXPECT_LT(taken.count(), 5.0) << "drawing " << how;
            EXPECT_EQ(cairo_status(cr.get()), CAIRO_STATUS_SUCCESS) << "drawing " << how;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Patterns, BadConfig,
                         ::testing::Values("plain", "ruled", "lined", "staves", "graph", "dotted", "isodotted",
                                           "isograph"),
                         [](const auto& info) { return std::string(info.param); });

struct StringOutput: OutputStream {
    std::string data;
    using OutputStream::write;
    void write(const char* d, size_t n) override { data.append(d, n); }
    void close() override {}
};

TEST(BadConfigValues, whatCannotBeReadLeavesTheDefault) {
    for (const char* bad: {"abc", "5x", "", "nan", "inf", "-inf", "1e400", "1.2.3", "0x10", "0X1p3"}) {
        SCOPED_TRACE(bad);
        const BackgroundConfig config(std::string("v=") + bad);
        double d = 7.5;
        EXPECT_FALSE(config.loadValue("v", d));
        EXPECT_EQ(d, 7.5);
        int i = 3;
        EXPECT_FALSE(config.loadValue("v", i));
        EXPECT_EQ(i, 3);
    }
    for (const char* bad: {"zzz", "", "12g", "123456789abc", "-1"}) {
        SCOPED_TRACE(bad);
        uint32_t hex = 5;
        EXPECT_FALSE(BackgroundConfig(std::string("v=") + bad).loadValueHex("v", hex));
        EXPECT_EQ(hex, 5U);
    }
    const BackgroundConfig good("a=1.5,b= 2 ,c=-3,d=1e2,e=c03030");
    double d = 0;
    EXPECT_TRUE(good.loadValue("a", d));
    EXPECT_EQ(d, 1.5);
    EXPECT_TRUE(good.loadValue("b", d));
    EXPECT_EQ(d, 2.0);
    int i = 0;
    EXPECT_TRUE(good.loadValue("c", i));
    EXPECT_EQ(i, -3);
    EXPECT_TRUE(good.loadValue("d", d));
    EXPECT_EQ(d, 100.0);
    uint32_t hex = 0;
    EXPECT_TRUE(good.loadValueHex("e", hex));
    EXPECT_EQ(hex, 0xc03030U);
}

TEST(BadConfigValues, staysInTheFileAsItIs) {
    const xoj::test::TempDir tmp;
    const std::string config = "r1=0,lw=abc,m1=1e300";
    const auto doc = xoj::test::documentWithPaper(tmp.path(), "graph", config);
    SaveHandler handler;
    handler.prepareSave(doc.get(), tmp.path() / "out.xopp");
    StringOutput out;
    handler.saveTo(&out);
    EXPECT_NE(out.data.find("config=\"" + config + "\""), std::string::npos) << out.data;
}

/// The corners of isometric paper are where its spacing puts them: the pen uses the spacing which is drawn
TEST(BadConfigValues, thePenSnapsToTheSpacingWhichIsDrawn) {
    const xoj::test::TempDir tmp;
    Settings settings(tmp.path() / "settings.xml");
    settings.setSnapGrid(true);
    settings.setSnapGridTolerance(0.5);
    auto snapped = [&](const std::string& config) {
        const auto doc = xoj::test::documentWithPaper(tmp.path(), "isograph", config);
        SnapToGridInputHandler snap(&settings);
        snap.setPageRef(doc->getPage(0));
        const Point p = snap.snapToGrid(Point(100.3, 120.2), false);
        EXPECT_TRUE(std::isfinite(p.x) && std::isfinite(p.y)) << config;
        return std::pair{p.x, p.y};
    };
    // Smaller than the smallest spacing: drawn with that one
    EXPECT_EQ(snapped("r1=0.0001"), snapped("r1=2"));
    // No spacing at all: the usual one
    for (const char* none: {"r1=0", "r1=-5", "r1=abc", "r1=nan"}) {
        EXPECT_EQ(snapped(none), snapped("r1=14.17")) << none;
    }
    // Too large for the page: nothing is drawn, so the pen snaps as on plain paper
    const auto plain = [&] {
        const auto doc = xoj::test::documentWithPaper(tmp.path(), "plain");
        SnapToGridInputHandler snap(&settings);
        snap.setPageRef(doc->getPage(0));
        const Point p = snap.snapToGrid(Point(100.3, 120.2), false);
        return std::pair{p.x, p.y};
    }();
    EXPECT_EQ(snapped("r1=1e300"), plain);
}

}  // namespace
