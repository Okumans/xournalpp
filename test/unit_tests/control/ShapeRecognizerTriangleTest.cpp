/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Sides which never meet make no triangle
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>   // for isfinite
#include <memory>  // for unique_ptr
#include <vector>  // for vector

#include <gtest/gtest.h>

#include "control/shaperecognizer/ShapeRecognizer.h"
#include "model/Point.h"
#include "model/Stroke.h"

namespace {
struct Line {
    Point from;
    Point to;
};

/// Draws the lines one after another, as separate strokes, and checks what the recognizer makes of each
void expectNoTriangle(const std::vector<Line>& lines) {
    ShapeRecognizer recognizer;
    for (const auto& [from, to]: lines) {
        Stroke stroke;
        stroke.setWidth(1);
        for (int i = 0; i <= 40; i++) {
            stroke.addPoint(Point(from.x + (to.x - from.x) * i / 40., from.y + (to.y - from.y) * i / 40.));
        }
        auto result = recognizer.recognizePatterns(&stroke, 5);
        EXPECT_NE(recognizer.lastKind(), ShapeRecognizer::RecognizedKind::Triangle);
        if (result) {
            for (const Point& p: result->getPointVector()) {
                EXPECT_TRUE(std::isfinite(p.x) && std::isfinite(p.y)) << p.x << ", " << p.y;
            }
        }
    }
}
}  // namespace

TEST(ShapeRecognizerTriangle, AlmostHorizontalStrokes) {
    expectNoTriangle({{{100, 100}, {200, 101}}, {{200, 101}, {300, 100}}, {{300, 100}, {100, 101}}});
}

TEST(ShapeRecognizerTriangle, AlmostVerticalStrokes) {
    expectNoTriangle({{{100, 100}, {101, 200}}, {{101, 200}, {100, 300}}, {{100, 300}, {101, 100}}});
}
