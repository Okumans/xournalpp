#include <cmath>   // for abs, cos, sin
#include <limits>  // for numeric_limits
#include <memory>  // for make_unique, unique_ptr
#include <vector>  // for vector

#include <gtest/gtest.h>

#include "control/tools/SelectionTransform.h"
#include "model/Font.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/TextAlignment.h"

namespace {
std::unique_ptr<Text> makeLabel(const char* text, double size = 12.0) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", size));
    t->setAlignment(TextAlignment::CENTER);
    t->setText(text);
    return t;
}

void expectSameFrame(const xoj::shape::Frame& a, const xoj::shape::Frame& b, double tol = 1e-9) {
    EXPECT_NEAR(a.centre.x, b.centre.x, tol);
    EXPECT_NEAR(a.centre.y, b.centre.y, tol);
    EXPECT_NEAR(a.width, b.width, tol);
    EXPECT_NEAR(a.height, b.height, tol);
    EXPECT_NEAR(a.angle, b.angle, tol);
}

void expectSamePoints(const std::vector<xoj::util::Point<double>>& a, const std::vector<xoj::util::Point<double>>& b,
                      double tol = 1e-9) {
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_NEAR(a[i].x, b[i].x, tol);
        EXPECT_NEAR(a[i].y, b[i].y, tol);
    }
}
}  // namespace

TEST(SelectionTransform, MatchesMakeMoveEffective) {
    // Compare SelectionTransform::apply against the explicit move -> scale -> rotate sequence that
    // EditSelectionContents::makeMoveEffective previously performed inline
    SelectionTransform t;
    t.mx = 17.5;
    t.my = -23.25;
    t.scale = true;
    t.sx0 = 120.0;
    t.sy0 = 80.0;
    t.fx = 1.45;
    t.fy = 0.72;
    t.rotate = true;
    t.rx = 180.0;
    t.ry = 140.0;
    t.angle = 0.43;
    t.restoreLineWidth = false;

    auto referenceApply = [&](Element& e) {
        if (t.mx != 0 || t.my != 0) {
            e.move(t.mx, t.my);
        }
        if (t.scale) {
            e.scale(t.sx0, t.sy0, t.fx, t.fy, 0, t.restoreLineWidth);
        }
        if (t.rotate) {
            e.rotate(t.rx, t.ry, t.angle);
        }
    };

    // Stroke
    auto strokeA = std::make_unique<Stroke>();
    strokeA->setWidth(2.5);
    strokeA->addPoint(Point(10, 20));
    strokeA->addPoint(Point(60, 80));
    strokeA->addPoint(Point(120, 40));
    auto strokeB = strokeA->clone();
    t.apply(*strokeA);
    referenceApply(*strokeB);
    auto* sb = static_cast<Stroke*>(strokeB.get());
    ASSERT_EQ(strokeA->getPointCount(), sb->getPointCount());
    for (std::size_t i = 0; i < strokeA->getPointCount(); ++i) {
        EXPECT_NEAR(strokeA->getPoint(i).x, sb->getPoint(i).x, 1e-9);
        EXPECT_NEAR(strokeA->getPoint(i).y, sb->getPoint(i).y, 1e-9);
    }
    EXPECT_NEAR(strokeA->getWidth(), sb->getWidth(), 1e-9);

    // Text
    auto textA = std::make_unique<Text>();
    textA->setFont(XojFont("Sans", 14));
    textA->setText("hello world");
    textA->move(50, 60);
    auto textB = textA->clone();
    t.apply(*textA);
    referenceApply(*textB);
    auto* tb = static_cast<Text*>(textB.get());
    EXPECT_NEAR(textA->getOrigin().x, tb->getOrigin().x, 1e-9);
    EXPECT_NEAR(textA->getOrigin().y, tb->getOrigin().y, 1e-9);
    EXPECT_NEAR(textA->getFontSize(), tb->getFontSize(), 1e-9);

    // Closed shape (rectangle)
    auto rectA = Shape::makeClosed(ShapeKind::Rectangle, {{150, 110}, 100, 60, 0.2}, Color(0xff0000U), {});
    auto rectB = rectA->clone();
    t.apply(*rectA);
    referenceApply(*rectB);
    expectSameFrame(rectA->getFrame(), static_cast<Shape*>(rectB.get())->getFrame());
    EXPECT_NEAR(rectA->getStyle().width, static_cast<Shape*>(rectB.get())->getStyle().width, 1e-9);

    // Linear shape (arrow)
    auto arrowA = Shape::makeLinear(ShapeKind::Arrow, {{40, 50}, {160, 130}}, Color(0x00ff00U), {});
    auto arrowB = arrowA->clone();
    t.apply(*arrowA);
    referenceApply(*arrowB);
    expectSamePoints(arrowA->getPoints(), static_cast<Shape*>(arrowB.get())->getPoints());
    EXPECT_NEAR(arrowA->getStyle().width, static_cast<Shape*>(arrowB.get())->getStyle().width, 1e-9);
}

TEST(SelectionTransform, ClampStopsAtLabel) {
    constexpr const char* THREE_LINE = "line one\nline two\nline three";

    auto makeRect = [&](double angle) {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto s = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 100, 60, angle}, Color(0xff0000U), style);
        s->setLabel(makeLabel(THREE_LINE));
        return s;
    };

    // 1. Bottom handle drag (fy = f, fx = 1, top edge fixed at y = 120)
    {
        auto rect = makeRect(0.0);
        ASSERT_TRUE(rect->labelFits(rect->getFrame()));
        const std::vector<const Shape*> list{rect.get()};
        const auto transformAt = [](double f) {
            SelectionTransform t;
            t.scale = true;
            t.sx0 = 150;
            t.sy0 = 120;
            t.fx = 1.0;
            t.fy = f;
            return t;
        };
        const double clamped = clampScaleForLabels(list, 0.2, transformAt);
        EXPECT_GT(clamped, 0.2);
        EXPECT_LE(clamped, 1.0);
        EXPECT_TRUE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, clamped, 0.0)));
        EXPECT_FALSE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, clamped - 1e-3, 0.0)));

        // Mirroring through zero is clamped to a positive factor that still fits (ruling 13)
        const double mirrored = clampScaleForLabels(list, -0.5, transformAt);
        EXPECT_GT(mirrored, 0.0);
        EXPECT_TRUE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, mirrored, 0.0)));
    }

    // 2. Width drag: shrinking width causes long text to wrap taller until it no longer fits the height
    {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 240, 48, 0.0}, Color(0xff0000U), style);
        rect->setLabel(makeLabel("alpha beta gamma delta epsilon zeta"));
        ASSERT_TRUE(rect->labelFits(rect->getFrame()));
        const std::vector<const Shape*> list{rect.get()};
        const auto transformAt = [](double f) {
            SelectionTransform t;
            t.scale = true;
            t.sx0 = 80;
            t.sy0 = 126;
            t.fx = f;
            t.fy = 1.0;
            return t;
        };
        const double clamped = clampScaleForLabels(list, 0.2, transformAt);
        EXPECT_GT(clamped, 0.2);
        EXPECT_LE(clamped, 1.0);
        EXPECT_TRUE(rect->labelFits(rect->scaledFrame(80, 126, clamped, 1.0, 0.0)));
        EXPECT_FALSE(rect->labelFits(rect->scaledFrame(80, 126, clamped - 1e-3, 1.0, 0.0)));
    }

    // 3. Corner drag (fx = f, fy = f)
    {
        auto rect = makeRect(0.0);
        const std::vector<const Shape*> list{rect.get()};
        const auto transformAt = [](double f) {
            SelectionTransform t;
            t.scale = true;
            t.sx0 = 150;
            t.sy0 = 120;
            t.fx = f;
            t.fy = f;
            return t;
        };
        const double clamped = clampScaleForLabels(list, 0.2, transformAt);
        EXPECT_GT(clamped, 0.2);
        EXPECT_LE(clamped, 1.0);
        EXPECT_TRUE(rect->labelFits(rect->scaledFrame(150, 120, clamped, clamped, 0.0)));
        EXPECT_FALSE(rect->labelFits(rect->scaledFrame(150, 120, clamped - 1e-3, clamped - 1e-3, 0.0)));
    }

    // 4. Rotated 30°
    {
        const double angle = 3.14159265358979323846 / 6.0;
        auto rect = makeRect(angle);
        const std::vector<const Shape*> list{rect.get()};
        const auto transformAt = [](double f) {
            SelectionTransform t;
            t.scale = true;
            t.sx0 = 150;
            t.sy0 = 120;
            t.fx = 1.0;
            t.fy = f;
            return t;
        };
        const double clamped = clampScaleForLabels(list, 0.2, transformAt);
        EXPECT_GT(clamped, 0.2);
        EXPECT_LE(clamped, 1.0);
        EXPECT_TRUE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, clamped, 0.0)));
        EXPECT_FALSE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, clamped - 1e-3, 0.0)));
    }

    // 5. Two-shape multi-selection: the most constraining shape wins
    {
        ShapeStyle style;
        style.corners = ShapeCorners::Sharp;
        auto loose = Shape::makeClosed(ShapeKind::Rectangle, {{100, 150}, 100, 120, 0.0}, Color(0xff0000U), style);
        loose->setLabel(makeLabel("short"));
        auto tight = Shape::makeClosed(ShapeKind::Rectangle, {{260, 150}, 100, 60, 0.0}, Color(0x00ff00U), style);
        tight->setLabel(makeLabel(THREE_LINE));

        const std::vector<const Shape*> both{loose.get(), tight.get()};
        const std::vector<const Shape*> onlyLoose{loose.get()};
        const std::vector<const Shape*> onlyTight{tight.get()};
        const auto transformAt = [](double f) {
            SelectionTransform t;
            t.scale = true;
            t.sx0 = 50;
            t.sy0 = 90;
            t.fx = 1.0;
            t.fy = f;
            return t;
        };
        const double cBoth = clampScaleForLabels(both, 0.2, transformAt);
        const double cLoose = clampScaleForLabels(onlyLoose, 0.2, transformAt);
        const double cTight = clampScaleForLabels(onlyTight, 0.2, transformAt);
        EXPECT_GT(cTight, cLoose);
        EXPECT_NEAR(cBoth, cTight, 1e-6);
        EXPECT_TRUE(loose->labelFits(loose->scaledFrame(50, 90, 1.0, cBoth, 0.0)));
        EXPECT_TRUE(tight->labelFits(tight->scaledFrame(50, 90, 1.0, cBoth, 0.0)));
        EXPECT_FALSE(tight->labelFits(tight->scaledFrame(50, 90, 1.0, cBoth - 1e-3, 0.0)));
    }
}

TEST(SelectionTransform, TheMatrixDoesTheSameToAPoint) {
    SelectionTransform t;
    t.mx = 12;
    t.my = -7;
    t.scale = true;
    t.sx0 = 30;
    t.sy0 = 40;
    t.fx = 1.5;
    t.fy = -0.8;
    t.rotate = true;
    t.rx = 55;
    t.ry = 66;
    t.angle = 0.7;
    Stroke stroke;
    stroke.addPoint(Point(10, 20));
    stroke.addPoint(Point(90, 50));
    const auto expected = t.matrix() * xoj::util::Point<double>(90, 50);
    t.apply(stroke);
    EXPECT_NEAR(stroke.getPoint(1).x, expected.x, 1e-9);
    EXPECT_NEAR(stroke.getPoint(1).y, expected.y, 1e-9);
}

TEST(SelectionTransform, RestoreLineWidth) {
    SelectionTransform t;
    t.scale = true;
    t.sx0 = 100.0;
    t.sy0 = 100.0;
    t.fx = 2.0;
    t.fy = 0.5;
    t.restoreLineWidth = true;

    auto referenceApply = [&](Element& e) { e.scale(t.sx0, t.sy0, t.fx, t.fy, 0, true); };

    auto strokeA = std::make_unique<Stroke>();
    strokeA->setWidth(3.0);
    strokeA->addPoint(Point(100, 100));
    strokeA->addPoint(Point(160, 140));
    auto strokeB = strokeA->clone();
    t.apply(*strokeA);
    referenceApply(*strokeB);
    EXPECT_NEAR(strokeA->getWidth(), static_cast<Stroke*>(strokeB.get())->getWidth(), 1e-9);
    EXPECT_NEAR(strokeA->getWidth(), 3.0, 1e-9);

    auto rectA = Shape::makeClosed(ShapeKind::Rectangle, {{150, 120}, 80, 50, 0.0}, Color(0xff0000U), {});
    auto rectB = rectA->clone();
    t.apply(*rectA);
    referenceApply(*rectB);
    expectSameFrame(rectA->getFrame(), static_cast<Shape*>(rectB.get())->getFrame());
    EXPECT_NEAR(rectA->getStyle().width, static_cast<Shape*>(rectB.get())->getStyle().width, 1e-9);

    auto arrowA = Shape::makeLinear(ShapeKind::Arrow, {{100, 100}, {180, 160}}, Color(0x00ff00U), {});
    auto arrowB = arrowA->clone();
    t.apply(*arrowA);
    referenceApply(*arrowB);
    expectSamePoints(arrowA->getPoints(), static_cast<Shape*>(arrowB.get())->getPoints());
    EXPECT_NEAR(arrowA->getStyle().width, static_cast<Shape*>(arrowB.get())->getStyle().width, 1e-9);
}

TEST(SelectionTransform, ClampEdgeCases) {
    constexpr const char* THREE_LINE = "line one\nline two\nline three";
    ShapeStyle style;
    style.corners = ShapeCorners::Sharp;
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 100, 60, 0.0}, Color(0xff0000U), style);
    rect->setLabel(makeLabel(THREE_LINE));
    ASSERT_TRUE(rect->labelFits(rect->getFrame()));
    const std::vector<const Shape*> list{rect.get()};

    int calls = 0;
    const auto transformAt = [&](double f) {
        ++calls;
        SelectionTransform t;
        t.scale = true;
        t.sx0 = 150;
        t.sy0 = 120;
        t.fx = 1.0;
        t.fy = f;
        return t;
    };

    // Early return on f == 1.0 and non-finite inputs (no transformAt evaluation)
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, 1.0, transformAt), 1.0);
    EXPECT_EQ(calls, 0);
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, std::numeric_limits<double>::quiet_NaN(), transformAt), 1.0);
    EXPECT_EQ(calls, 0);
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, std::numeric_limits<double>::infinity(), transformAt), 1.0);
    EXPECT_EQ(calls, 0);
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, -std::numeric_limits<double>::infinity(), transformAt), 1.0);
    EXPECT_EQ(calls, 0);

    // f == 0.0 clamps to smallest positive factor that still fits
    const double zeroClamped = clampScaleForLabels(list, 0.0, transformAt);
    EXPECT_GT(zeroClamped, 0.0);
    EXPECT_LE(zeroClamped, 1.0);
    EXPECT_TRUE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, zeroClamped, 0.0)));
    EXPECT_FALSE(rect->labelFits(rect->scaledFrame(150, 120, 1.0, zeroClamped - 1e-3, 0.0)));

    // Already-unfitted state at f = 1: shrinking returns 1.0, growing is allowed
    auto tiny = rect->getGeometry();
    tiny.frame.height = 5.0;
    rect->setGeometry(tiny);
    ASSERT_FALSE(rect->labelFits(rect->getFrame()));
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, 0.5, transformAt), 1.0);
    EXPECT_DOUBLE_EQ(clampScaleForLabels(list, 1.5, transformAt), 1.5);
}

TEST(SelectionTransform, ClampStopsHorizontalOverflowOnLongWord) {
    ShapeStyle style;
    style.corners = ShapeCorners::Round;
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{200, 150}, 240, 80, 0.0}, Color(0xff0000U), style);
    rect->setLabel(makeLabel("this is something", 20.0));
    ASSERT_TRUE(rect->labelFits(rect->getFrame()));
    const std::vector<const Shape*> list{rect.get()};
    const auto transformAt = [](double f) {
        SelectionTransform t;
        t.scale = true;
        t.sx0 = 80;
        t.sy0 = 110;
        t.fx = f;
        t.fy = 1.0;
        return t;
    };
    const double clamped = clampScaleForLabels(list, 0.2, transformAt);
    EXPECT_GT(clamped, 0.2);
    EXPECT_LE(clamped, 1.0);

    const xoj::shape::Frame atClamped = rect->scaledFrame(80, 110, clamped, 1.0, 0.0);
    EXPECT_TRUE(rect->labelFits(atClamped));
    EXPECT_FALSE(rect->labelFits(rect->scaledFrame(80, 110, clamped - 1e-3, 1.0, 0.0)));

    auto copy = rect->getLabel()->cloneText();
    const double wrap = xoj::shape::closedLabelBox(ShapeKind::Rectangle, atClamped).wrapWidth;
    copy->setWrap(wrap);
    EXPECT_LE(copy->getEffectiveBounds().width, wrap + 0.5);
}
