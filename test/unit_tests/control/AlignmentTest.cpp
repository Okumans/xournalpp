/*
 * Xournal++
 *
 * What moves together when a selection is aligned, and how far
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <numeric>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include "../../common/Handwriting.h"
#include "control/align/Alignment.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"

using namespace xoj::align;
using xoj::util::Rectangle;
using P = xoj::util::Point<double>;

namespace {

struct Elements {
    std::vector<std::unique_ptr<Element>> owned;
    std::vector<Element*> all;

    template <class T>
    T* add(std::unique_ptr<T> e) {
        T* p = e.get();
        all.push_back(p);
        owned.push_back(std::move(e));
        return p;
    }

    Stroke* stroke(double x1, double y1, double x2, double y2, StrokeTool tool = StrokeTool::PEN) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(tool);
        s->setWidth(2);
        s->addPoint(Point(x1, y1));
        s->addPoint(Point(x2, y2));
        return add(std::move(s));
    }

    Shape* box(double x, double y, double w, double h, double rotation = 0) {
        return add(Shape::makeClosed(ShapeKind::Rectangle, {{x + w / 2, y + h / 2}, w, h, rotation}, Color(0U), {}));
    }

    Shape* arrow(P a, P b) { return add(Shape::makeLinear(ShapeKind::Arrow, {a, b}, Color(0U), {})); }
};

/// The bounds of each unit after the moves
std::vector<Rectangle<double>> moved(const std::vector<AlignUnit>& units, const std::vector<Move>& moves) {
    std::vector<Rectangle<double>> result;
    for (const auto& u: units) {
        result.push_back(u.bounds);
    }
    for (const Move& m: moves) {
        result[m.unit] = result[m.unit].translated(m.dx, m.dy);
    }
    return result;
}

AlignUnit unit(double x, double y, double w, double h, bool movable = true) { return {{}, {x, y, w, h}, movable}; }

TEST(Alignment, eachEdgeAndTheCentresLineUpWithTheTarget) {
    const std::vector<AlignUnit> units{unit(10, 20, 30, 10), unit(100, 90, 10, 40)};
    const Rectangle<double> target = *boundsOf(units);  // x 10..110, y 20..130
    struct Case {
        AlignEdge edge;
        double x0, y0, x1, y1;
    };
    for (const Case& c: {Case{AlignEdge::LEFT, 10, 20, 10, 90}, Case{AlignEdge::CENTER, 45, 20, 55, 90},
                         Case{AlignEdge::RIGHT, 80, 20, 100, 90}, Case{AlignEdge::TOP, 10, 20, 100, 20},
                         Case{AlignEdge::MIDDLE, 10, 70, 100, 55}, Case{AlignEdge::BOTTOM, 10, 120, 100, 90},
                         Case{AlignEdge::BOTH, 45, 70, 55, 55}}) {
        SCOPED_TRACE(static_cast<int>(c.edge));
        const auto after = moved(units, align(units, c.edge, target));
        EXPECT_DOUBLE_EQ(after[0].x, c.x0);
        EXPECT_DOUBLE_EQ(after[0].y, c.y0);
        EXPECT_DOUBLE_EQ(after[1].x, c.x1);
        EXPECT_DOUBLE_EQ(after[1].y, c.y1);
    }
}

TEST(Alignment, whatIsInPlaceCannotMoveOrStaysIsLeftOut) {
    const Rectangle<double> page{0, 0, 200, 300};
    const std::vector<AlignUnit> units{unit(0, 0, 10, 10), unit(1e-4, 50, 10, 10), unit(30, 0, 10, 10, false),
                                       unit(40, 0, 10, 10)};
    const auto moves = align(units, AlignEdge::LEFT, page);
    ASSERT_EQ(moves.size(), 1U);
    EXPECT_EQ(moves[0].unit, 3U);
    EXPECT_TRUE(align(units, AlignEdge::LEFT, page, 3).empty());  // that one is to stay
    EXPECT_FALSE(boundsOf(std::vector<AlignUnit>{}).has_value());
}

TEST(Alignment, closeStrokesOfOneToolAreOneUnit) {
    Elements e;
    e.stroke(0, 0, 10, 10);
    e.stroke(25.9, 0, 40, 10);  // 15.9 to the right
    e.stroke(57, 0, 70, 10);    // 17 further
    e.stroke(0, 12, 10, 20, StrokeTool::HIGHLIGHTER);
    e.stroke(12, 12, 20, 20, StrokeTool::HIGHLIGHTER);
    const auto units = unitsOf(e.all);
    ASSERT_EQ(units.size(), 3U);
    EXPECT_EQ(units[0].elements, (std::vector<Element*>{e.all[0], e.all[1]}));
    EXPECT_DOUBLE_EQ(units[0].bounds.width, 40);
    EXPECT_EQ(units[1].elements, (std::vector<Element*>{e.all[2]}));
    EXPECT_EQ(units[2].elements, (std::vector<Element*>{e.all[3], e.all[4]}));
    // Across a corner the distance is the straight one
    Elements corner;
    corner.stroke(0, 0, 10, 10);
    corner.stroke(22, 22, 30, 30);  // 12 and 12: 16.97
    EXPECT_EQ(unitsOf(corner.all).size(), 2U);
}

TEST(Alignment, shapesTextsAndPicturesNeverJoin) {
    Elements e;
    e.stroke(12, 12, 20, 20);
    e.box(10, 10, 40, 40);
    auto text = std::make_unique<Text>();
    text->setText("in the box");
    text->move(12, 24);
    e.add(std::move(text));
    e.stroke(21, 21, 30, 30);
    const auto units = unitsOf(e.all);
    ASSERT_EQ(units.size(), 3U);
    EXPECT_EQ(units[0].elements.size(), 2U);  // the two strokes, where the first of them was
    EXPECT_EQ(units[1].elements, (std::vector<Element*>{e.all[1]}));
    EXPECT_EQ(units[2].elements, (std::vector<Element*>{e.all[2]}));
}

TEST(Alignment, attachedArrowsFollowAndDoNotCount) {
    Elements e;
    Shape* box = e.box(10, 10, 40, 40);
    box->setBindingId(7);
    Shape* attached = e.arrow({50, 30}, {400, 30});
    attached->setBinding(ShapeEnd::Start, {7});
    Shape* loose = e.arrow({60, 80}, {90, 80});
    const auto units = unitsOf(e.all);
    ASSERT_EQ(units.size(), 2U);
    EXPECT_EQ(units[1].elements, (std::vector<Element*>{loose}));
    EXPECT_LT(boundsOf(units)->width, 100);
}

TEST(Alignment, highlightsMadeFromPdfTextStayOnTheirWords) {
    Elements e;
    Stroke* mark = e.stroke(20, 20, 120, 20, StrokeTool::HIGHLIGHTER);
    mark->setStrokeCapStyle(StrokeCapStyle::BUTT);
    Stroke* byHand = e.stroke(300, 300, 320, 300, StrokeTool::HIGHLIGHTER);  // round ends
    const auto units = unitsOf(e.all);
    ASSERT_EQ(units.size(), 2U);
    EXPECT_FALSE(units[0].movable);
    EXPECT_TRUE(units[1].movable);
    const auto moves = align(units, AlignEdge::LEFT, *boundsOf(units));
    ASSERT_EQ(moves.size(), 1U);
    EXPECT_EQ(units[moves[0].unit].elements.front(), byHand);
    EXPECT_DOUBLE_EQ(moves[0].dx, -280);
}

TEST(Alignment, turnedObjectsAreLinedUpByTheUprightBoxAroundThem) {
    Elements e;
    e.box(100, 100, 40, 20, std::numbers::pi / 2);  // seen: 20 wide, 40 high
    auto text = std::make_unique<Text>();
    text->setText("turned by a quarter");
    text->move(200, 200);
    Text* t = e.add(std::move(text));
    const Rectangle<double> flat = t->getSnappedBounds();
    t->rotate(flat.x, flat.y, std::numbers::pi / 2);
    const auto units = unitsOf(e.all);
    EXPECT_NEAR(units[0].bounds.width, 20, 1e-6);
    EXPECT_NEAR(units[0].bounds.height, 40, 1e-6);
    EXPECT_NEAR(units[1].bounds.width, flat.height, 1e-6);
    EXPECT_NEAR(units[1].bounds.height, flat.width, 1e-6);
}

TEST(Alignment, aLabelMovesWithItsShapeAndDoesNotCount) {
    Elements e;
    Shape* box = e.box(100, 100, 30, 30);
    auto label = std::make_unique<Text>();
    label->setText("a label which is far longer than the little box is wide");
    box->setLabel(std::move(label));
    EXPECT_NEAR(unitsOf(e.all)[0].bounds.width, 30, 1e-6);
}

TEST(Alignment, aLinkObjectIsAlignedLikeAText) {
    Elements e;
    auto link = std::make_unique<Link>();
    link->setText("a link");
    link->move(50, 60);
    e.add(std::move(link));
    const auto units = unitsOf(e.all);
    ASSERT_EQ(units.size(), 1U);
    EXPECT_TRUE(units[0].movable);
    EXPECT_EQ(units[0].bounds.x, e.all[0]->getSnappedBounds().x);
}

TEST(Alignment, madeUpHandwritingStaysInOnePieceAndSketchesStayApart) {
    const auto count = [](const std::vector<std::unique_ptr<Stroke>>& strokes) {
        std::vector<Element*> all;
        for (const auto& s: strokes) {
            all.push_back(s.get());
        }
        return unitsOf(all).size();
    };
    for (double xHeight: {5.0, 8.0, 12.0}) {
        SCOPED_TRACE(xHeight);
        xoj::test::Handwriting text(xHeight);
        for (int line = 0; line < 6; ++line) {
            text.line(60, 100 + line * 2.7 * xHeight, 6);
        }
        EXPECT_EQ(count(text.strokes), 1U);
    }
    Elements sketches;
    for (double x: {100.0, 170.0}) {  // 30 apart
        sketches.stroke(x, 100, x + 40, 101);
        sketches.stroke(x + 40, 100, x + 39, 140);
        sketches.stroke(x + 8, 130, x + 32, 110);
    }
    EXPECT_EQ(unitsOf(sketches.all).size(), 2U);
}

TEST(Alignment, theSweepFindsTheSameSetsAsComparingAll) {
    std::mt19937 random(5);
    const auto in = [&](double a, double b) { return std::uniform_real_distribution<double>(a, b)(random); };
    for (int run = 0; run < 40; ++run) {
        Elements e;
        const double width = run % 2 ? 1000 : 100;
        for (int i = 0; i < 150; ++i) {
            const double x = in(0, width);
            const double y = in(0, 1100 - width);
            e.stroke(x, y, x + in(0, 30), y + in(0, 30));
        }
        std::vector<size_t> root(e.all.size());
        std::iota(root.begin(), root.end(), size_t{0});
        const auto find = [&](size_t i) {
            while (root[i] != i) {
                i = root[i];
            }
            return i;
        };
        for (size_t i = 0; i < e.all.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                const auto &a = e.all[i]->getSnappedBounds(), &b = e.all[j]->getSnappedBounds();
                const double dx = std::max({0.0, a.x - b.x - b.width, b.x - a.x - a.width});
                const double dy = std::max({0.0, a.y - b.y - b.height, b.y - a.y - a.height});
                if (std::hypot(dx, dy) < HANDWRITING_GAP && find(i) != find(j)) {
                    root[find(i)] = find(j);
                }
            }
        }
        size_t expected = 0;
        for (size_t i = 0; i < e.all.size(); ++i) {
            expected += find(i) == i;
        }
        ASSERT_EQ(unitsOf(e.all).size(), expected) << "run " << run;
    }
}

}  // namespace
