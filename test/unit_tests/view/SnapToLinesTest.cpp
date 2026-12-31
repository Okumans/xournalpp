/*
 * Xournal++
 *
 * The pen snaps to what one sees. Each paper is painted, its lines and dots are found in the picture, and the snapped
 * places are compared with those: not with the formulas which draw them.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "control/settings/Settings.h"
#include "control/tools/SnapToGridInputHandler.h"
#include "model/Document.h"
#include "model/Point.h"
#include "model/XojPage.h"
#include "util/raii/CairoWrappers.h"
#include "view/background/BackgroundView.h"

#include "PagePatternPages.h"
#include "TempDir.h"

namespace {

constexpr double ZOOM = 4.0;
/// How far a snapped place may be from the middle of a painted line, in points
constexpr double NEAR = 0.3;
constexpr double GRID = 14.17;

struct Paper {
    std::string style;
    std::string config = "";
    double width = 200.0;
    double height = 240.0;
};

std::string describe(const Paper& p) {
    return p.style + " " + p.config + " " + std::to_string(p.width) + "x" + std::to_string(p.height);
}

/// What is painted on a paper: a pixel is ink if it is not white
struct Painting {
    int w = 0;
    int h = 0;
    std::vector<uint8_t> ink;

    bool at(int x, int y) const {
        return x >= 0 && y >= 0 && x < w && y < h && ink[static_cast<size_t>(y) * w + static_cast<size_t>(x)];
    }
    bool inkAt(double x, double y) const { return at(static_cast<int>(x * ZOOM), static_cast<int>(y * ZOOM)); }

    /// The middles, in points, of the rows which are ink over more than `share` of the width
    std::vector<double> rows(double share) const {
        return runs(h, w, share, [&](int i, int j) { return at(j, i); });
    }
    std::vector<double> columns(double share) const {
        return runs(w, h, share, [&](int i, int j) { return at(i, j); });
    }

    template <class Pixel>
    static std::vector<double> runs(int count, int length, double share, Pixel pixel) {
        std::vector<double> res;
        int start = -1;
        for (int i = 0; i <= count; ++i) {
            int dark = 0;
            for (int j = 0; i < count && j < length; ++j) {
                dark += pixel(i, j);
            }
            if (i < count && dark > share * length) {
                start = start < 0 ? i : start;
            } else if (start >= 0) {
                res.push_back(0.5 * (start + i) / ZOOM);
                start = -1;
            }
        }
        return res;
    }

    /// The middles of the separate spots of ink
    std::vector<Point> dots() const {
        std::vector<Point> res;
        std::vector<uint8_t> seen(ink.size());
        std::vector<std::pair<int, int>> todo;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (!at(x, y) || seen[static_cast<size_t>(y) * w + x]) {
                    continue;
                }
                double sx = 0;
                double sy = 0;
                int n = 0;
                todo = {{x, y}};
                seen[static_cast<size_t>(y) * w + x] = 1;
                while (!todo.empty()) {
                    const auto [cx, cy] = todo.back();
                    todo.pop_back();
                    sx += cx + 0.5;
                    sy += cy + 0.5;
                    ++n;
                    for (const auto& [nx, ny]: {std::pair{cx + 1, cy}, {cx - 1, cy}, {cx, cy + 1}, {cx, cy - 1}}) {
                        if (at(nx, ny) && !seen[static_cast<size_t>(ny) * w + nx]) {
                            seen[static_cast<size_t>(ny) * w + nx] = 1;
                            todo.emplace_back(nx, ny);
                        }
                    }
                }
                res.emplace_back(sx / n / ZOOM, sy / n / ZOOM);
            }
        }
        return res;
    }

    /// How many separate lines leave this place: a crossing of two lines has 4, the middle of one line 2
    int arms(const Point& p) const {
        constexpr int STEPS = 360;
        int res = 0;
        bool before = inkAt(p.x + 2.5, p.y);
        for (int i = 1; i <= STEPS; ++i) {
            const double a = 2 * M_PI * i / STEPS;
            const bool now = inkAt(p.x + 2.5 * std::cos(a), p.y + 2.5 * std::sin(a));
            res += now && !before;
            before = now;
        }
        return res;
    }
};

struct Fixture {
    xoj::test::TempDir tmp;
    Settings settings{tmp.path() / "settings.xml"};
    std::unique_ptr<Document> doc;
    std::unique_ptr<SnapToGridInputHandler> snap;
    Painting painting;

    /// @param tile paint the page in squares of this size (in points), each with its own clip; 0: at once
    explicit Fixture(const Paper& paper, double tolerance = 0.5, int tile = 0) {
        settings.setSnapGrid(true);
        settings.setSnapGridSize(GRID);
        settings.setSnapGridTolerance(tolerance);
        const std::string config = paper.config.empty() ? "f1=000000,f2=000000" : paper.config + ",f1=000000,f2=000000";
        doc = xoj::test::documentWithPaper(tmp.path(), paper.style, config, "#ffffffff", paper.width, paper.height);
        const auto page = doc->getPage(0);
        snap = std::make_unique<SnapToGridInputHandler>(&settings);
        snap->setPageRef(page);

        const int w = static_cast<int>(std::ceil(paper.width * ZOOM));
        const int h = static_cast<int>(std::ceil(paper.height * ZOOM));
        xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h), xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_scale(cr.get(), ZOOM, ZOOM);
        const double size = tile > 0 ? tile : std::max(paper.width, paper.height);
        for (double top = 0; top < paper.height; top += size) {
            for (double left = 0; left < paper.width; left += size) {
                cairo_save(cr.get());
                cairo_rectangle(cr.get(), left, top, size, size);
                cairo_clip(cr.get());
                xoj::view::BackgroundView::drawForPage(cr.get(), page, xoj::view::BACKGROUND_WITHOUT_PDF);
                cairo_restore(cr.get());
            }
        }
        cairo_surface_flush(surface.get());
        painting.w = w;
        painting.h = h;
        painting.ink.resize(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const uint32_t*>(cairo_image_surface_get_data(surface.get()) +
                                                                y * cairo_image_surface_get_stride(surface.get()));
            for (int x = 0; x < w; ++x) {
                painting.ink[static_cast<size_t>(y) * w + x] = (row[x] & 0xffU) < 0xe0U;
            }
        }
    }
};

bool isNear(const std::vector<double>& lines, double v) {
    return std::ranges::any_of(lines, [v](double l) { return std::abs(l - v) <= NEAR; });
}

/// On a multiple of the grid size of the settings
bool onSettingsGrid(double v) { return std::abs(std::remainder(v, GRID)) < 1e-9; }

std::vector<Paper> linePapers() {
    return {{"ruled"},
            {"ruled", "r1=31"},
            {"ruled", "r1=9.5", 320, 410},
            {"lined"},
            {"lined", "r1=19,m1=40"},
            {"lined", "m1=-40", 300, 200},
            {"graph"},
            {"graph", "r1=23"},
            {"graph", "r1=19,m1=40"},
            {"graph", "r1=11,m1=20,rm=1,bli=5,blw=2", 310, 260},
            {"graph", "r1=17.3", 410, 310}};
}

/// Lines across the page, and where the paper has them down the page too
TEST(SnapToLines, snapsToPaintedLines) {
    for (const Paper& paper: linePapers()) {
        SCOPED_TRACE(describe(paper));
        Fixture f(paper, 1.0);
        const bool squared = paper.style == "graph";
        const auto rows = f.painting.rows(0.5);
        const auto columns = f.painting.columns(0.5);
        ASSERT_FALSE(rows.empty());

        for (const double y: rows) {
            EXPECT_NEAR(f.snap->snapVertically(y + 0.4, false), y, NEAR) << "a painted line across, at " << y;
        }
        for (const double x: columns) {
            EXPECT_NEAR(f.snap->snapHorizontally(x + 0.4, false), x, NEAR) << "a painted line down, at " << x;
        }
        int wrong = 0;
        for (double y = 0.3; y < paper.height && wrong < 5; y += 1.3) {
            const double got = f.snap->snapVertically(y, false);
            if (got != y && !isNear(rows, got)) {
                ADD_FAILURE() << "y " << y << " went to " << got << ", where no line is";
                ++wrong;
            }
        }
        for (double x = 0.3; x < paper.width && wrong < 10; x += 1.3) {
            const double got = f.snap->snapHorizontally(x, false);
            // Without lines down the page the grid of the settings stays in force, beside a margin line
            if (got != x && !isNear(columns, got) && (squared || !onSettingsGrid(got))) {
                ADD_FAILURE() << "x " << x << " went to " << got << ", where no line is";
                ++wrong;
            }
        }
        for (double x = 3; x < paper.width && wrong < 15; x += 7.7) {
            for (double y = 3; y < paper.height && wrong < 15; y += 5.3) {
                const Point got = f.snap->snapToGrid(Point(x, y), false);
                if (got.x == x && got.y == y) {
                    continue;
                }
                // Above the first and below the last line only one direction snaps: the other stays where it was
                if ((got.y != y && !isNear(rows, got.y)) ||
                    (got.x != x && !isNear(columns, got.x) && (squared || !onSettingsGrid(got.x)))) {
                    ADD_FAILURE() << "(" << x << ", " << y << ") went to (" << got.x << ", " << got.y << ")";
                    ++wrong;
                }
            }
        }
    }
}

std::vector<Paper> dotPapers() {
    return {{"dotted"},    {"dotted", "r1=20,lw=4"},    {"dotted", "r1=13.7", 330, 270},
            {"isodotted"}, {"isodotted", "r1=25,lw=3"}, {"isodotted", "r1=19.5", 370, 290}};
}

TEST(SnapToLines, snapsToPaintedDots) {
    for (const Paper& paper: dotPapers()) {
        SCOPED_TRACE(describe(paper));
        Fixture f(paper, 1.0);
        const auto dots = f.painting.dots();
        ASSERT_FALSE(dots.empty());

        int wrong = 0;
        for (const Point& dot: dots) {
            const Point got = f.snap->snapToGrid(Point(dot.x + 0.4, dot.y - 0.4), false);
            if (std::hypot(got.x - dot.x, got.y - dot.y) > NEAR && ++wrong < 5) {
                ADD_FAILURE() << "beside the dot at (" << dot.x << ", " << dot.y << ") went to (" << got.x << ", "
                              << got.y << ")";
            }
        }
        for (double x = 1; x < paper.width && wrong < 10; x += 4.7) {
            for (double y = 1; y < paper.height && wrong < 10; y += 3.9) {
                const Point got = f.snap->snapToGrid(Point(x, y), false);
                if ((got.x != x || got.y != y) && std::ranges::none_of(dots, [&](const Point& d) {
                        return std::hypot(got.x - d.x, got.y - d.y) <= NEAR;
                    })) {
                    ADD_FAILURE() << "(" << x << ", " << y << ") went to (" << got.x << ", " << got.y
                                  << "), where no dot is";
                    ++wrong;
                }
            }
        }
    }
}

/// A screen paints a page in parts, and again where something changed: the same dots as the page painted at once
TEST(SnapToLines, aPartPaintedAgainHasTheDotsOfTheWholePage) {
    for (const Paper& paper: dotPapers()) {
        for (const int tile: {37, 64, 131}) {
            SCOPED_TRACE(describe(paper) + " tiles of " + std::to_string(tile));
            const Fixture whole(paper);
            const Fixture parts(paper, 0.5, tile);
            int different = 0;
            int lowest = 0;
            for (size_t i = 0; i < whole.painting.ink.size(); ++i) {
                if (whole.painting.ink[i] != parts.painting.ink[i]) {
                    ++different;
                    lowest = static_cast<int>(i) / whole.painting.w;
                }
            }
            EXPECT_EQ(different, 0) << "down to " << lowest / ZOOM << " pt";
        }
    }
}

/// The corners of the triangles, where several lines cross: not the middles of their upright sides
TEST(SnapToLines, snapsToTheCornersOfTheTriangles) {
    for (const Paper& paper: {Paper{"isograph"}, Paper{"isograph", "r1=25"}, Paper{"isograph", "r1=33", 380, 300}}) {
        SCOPED_TRACE(describe(paper));
        Fixture f(paper, 1.0);
        int wrong = 0;
        int snapped = 0;
        for (double x = 1; x < paper.width && wrong < 5; x += 4.7) {
            for (double y = 1; y < paper.height && wrong < 5; y += 3.9) {
                const Point got = f.snap->snapToGrid(Point(x, y), false);
                if (got.x == x && got.y == y) {
                    continue;
                }
                ++snapped;
                if (!f.painting.inkAt(got.x, got.y) || f.painting.arms(got) < 3) {
                    ADD_FAILURE() << "(" << x << ", " << y << ") went to (" << got.x << ", " << got.y
                                  << "), where no lines cross";
                    ++wrong;
                }
            }
        }
        EXPECT_GT(snapped, 100);
    }
}

/// On a stave: the five lines, and the four places between them
TEST(SnapToLines, snapsToTheLinesAndSpacesOfStaves) {
    for (const Paper& paper: {Paper{"staves"}, Paper{"staves", "lw=1.5"}, Paper{"staves", "", 420, 520}}) {
        SCOPED_TRACE(describe(paper));
        Fixture f(paper, 1.0);
        const auto rows = f.painting.rows(0.3);
        const auto barLines = f.painting.columns(0.15);
        ASSERT_EQ(rows.size() % 5, 0U);
        ASSERT_FALSE(rows.empty());
        std::vector<double> places = rows;
        for (size_t i = 1; i < rows.size(); ++i) {
            if (rows[i] - rows[i - 1] < 7) {
                places.push_back(0.5 * (rows[i] + rows[i - 1]));
            }
        }
        for (const double y: places) {
            EXPECT_NEAR(f.snap->snapVertically(y + 0.4, false), y, NEAR) << y;
        }
        ASSERT_EQ(barLines.size(), 2U);
        for (const double x: barLines) {
            EXPECT_NEAR(f.snap->snapHorizontally(x + 0.4, false), x, NEAR) << x;
        }
        int wrong = 0;
        for (double y = 0.3; y < paper.height && wrong < 5; y += 0.7) {
            const double got = f.snap->snapVertically(y, false);
            if (got != y && !isNear(places, got)) {
                ADD_FAILURE() << "y " << y << " went to " << got << ", where no line or space of a stave is";
                ++wrong;
            }
        }
    }
}

/// Above, below and between the lines of a paper, the direction without lines keeps the grid of the settings, and a
/// move (snapToGrid) says the same as a resize (snapHorizontally and snapVertically)
TEST(SnapToLines, besideTheLinesTheOtherDirectionSnapsAlone) {
    struct Place {
        Paper paper;
        double y;  ///< with no line across within half a spacing
    };
    for (const Place& place: {Place{{"ruled"}, 40}, Place{{"ruled"}, 215}, Place{{"lined"}, 40}, Place{{"lined"}, 215},
                              Place{{"staves"}, 40}, Place{{"staves"}, 121}}) {
        SCOPED_TRACE(describe(place.paper) + " at " + std::to_string(place.y));
        Fixture f(place.paper);
        const Point got = f.snap->snapToGrid(Point(43, place.y), false);
        EXPECT_EQ(got.y, place.y);
        EXPECT_EQ(got.x, f.snap->snapHorizontally(43, false));
        for (double x = 0.3; x < place.paper.width; x += 1.3) {
            const Point moved = f.snap->snapToGrid(Point(x, place.y), false);
            EXPECT_EQ(moved.x, f.snap->snapHorizontally(x, false)) << x;
            EXPECT_EQ(moved.y, f.snap->snapVertically(place.y, false)) << x;
        }
    }
    Fixture lined({"lined"});
    EXPECT_EQ(lined.snap->snapToGrid(Point(71, 40), false).x, 72) << "the margin line in the header";
    Fixture ruled({"ruled"});
    EXPECT_DOUBLE_EQ(ruled.snap->snapToGrid(Point(43, 40), false).x, 3 * GRID);
}

/// Paper without lines, and a paper whose lines do not fit on the page, leave the grid of the settings
TEST(SnapToLines, paperWithoutLinesHasTheGridOfTheSettings) {
    for (const Paper& paper: {Paper{"plain"}, Paper{"ruled", "", 200, 100}, Paper{"graph", "m1=150"},
                              Paper{"staves", "", 200, 100}, Paper{"dotted", "r1=500"}}) {
        SCOPED_TRACE(describe(paper));
        Fixture f(paper);
        const Point got = f.snap->snapToGrid(Point(28.6, 42.9), false);
        EXPECT_DOUBLE_EQ(got.x, 2 * GRID);
        EXPECT_DOUBLE_EQ(got.y, 3 * GRID);
    }
}

}  // namespace
