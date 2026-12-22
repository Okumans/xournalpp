#include <cmath>   // for sqrt
#include <vector>  // for vector

#include <gtest/gtest.h>

#include "model/ShapeLabelLayout.h"

using namespace xoj::shape;

TEST(ShapeLabelLayout, InnerBoxes) {
    const Frame frame{{50, 30}, 100, 60, 0.7};
    const auto rect = closedLabelBox(ShapeKind::Rectangle, frame);
    EXPECT_NEAR(rect.wrapWidth, 88, 1e-9);
    EXPECT_DOUBLE_EQ(rect.centre.x, 50);
    EXPECT_DOUBLE_EQ(rect.centre.y, 30);
    EXPECT_DOUBLE_EQ(rect.angle, 0.7);
    EXPECT_NEAR(closedLabelBox(ShapeKind::Diamond, frame).wrapWidth, 50, 1e-9);
    EXPECT_NEAR(closedLabelBox(ShapeKind::Ellipse, frame).wrapWidth, 70.71, 0.01);
}

TEST(ShapeLabelLayout, TinyFramesStillWrapAtAPositiveWidth) {
    EXPECT_GE(closedLabelBox(ShapeKind::Rectangle, {{0, 0}, 4, 4, 0}).wrapWidth, 1.0);
}

TEST(ShapeLabelLayout, InnerHeightAndHeightToFitAreInverses) {
    for (const auto kind: {ShapeKind::Rectangle, ShapeKind::Diamond, ShapeKind::Ellipse}) {
        for (const double h: {0.0, 1.0, 17.5, 60.0, 400.25}) {
            EXPECT_NEAR(heightToFit(kind, innerHeight(kind, h)), h, 1e-9);
            EXPECT_NEAR(innerHeight(kind, heightToFit(kind, h)), h, 1e-9);
        }
    }
    EXPECT_DOUBLE_EQ(innerHeight(ShapeKind::Rectangle, 60), 48);
    EXPECT_DOUBLE_EQ(innerHeight(ShapeKind::Diamond, 60), 30);
    EXPECT_NEAR(innerHeight(ShapeKind::Ellipse, 60), 60 / std::sqrt(2.0), 1e-9);
}

TEST(ShapeLabelLayout, LinearMidpoint) {
    OutlinePath body;
    body.pts = {{0, 0}, {100, 0}, {100, 100}};
    const auto box = linearLabelBox(body);
    EXPECT_NEAR(box.centre.x, 100, 1e-9);
    EXPECT_NEAR(box.centre.y, 0, 1e-9);
    EXPECT_DOUBLE_EQ(box.angle, 0);
    EXPECT_DOUBLE_EQ(box.wrapWidth, LINEAR_LABEL_MAX_WIDTH);
}

TEST(ShapeLabelLayout, LinearMidpointInsideASegment) {
    OutlinePath body;
    body.pts = {{0, 0}, {30, 0}, {30, 70}};
    const auto box = linearLabelBox(body);  // length 100: the midpoint is 50 along, 20 up the second segment
    EXPECT_NEAR(box.centre.x, 30, 1e-9);
    EXPECT_NEAR(box.centre.y, 20, 1e-9);
}

TEST(ShapeLabelLayout, LinearMidpointOfDegeneratePaths) {
    OutlinePath body;
    EXPECT_DOUBLE_EQ(linearLabelBox(body).centre.x, 0);
    body.pts = {{7, 9}, {7, 9}};
    EXPECT_DOUBLE_EQ(linearLabelBox(body).centre.x, 7);
    EXPECT_DOUBLE_EQ(linearLabelBox(body).centre.y, 9);
}
