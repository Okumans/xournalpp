/*
 * Xournal++
 *
 * Xournal Shape recognizer
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>   // for array
#include <memory>  // for unique_ptr

#include "RecoSegment.h"
#include "ShapeRecognizerConfig.h"  // for MAX_POLYGON_SIDES

class Shape;
class Stroke;
class Point;
class Inertia;
struct RecoSegment;

class ShapeRecognizer {
public:
    ShapeRecognizer();
    virtual ~ShapeRecognizer();

    /// What the last recognizePatterns() call recognised
    enum class RecognizedKind { None, Line, Triangle, Rectangle, Circle, Other };

    auto recognizePatterns(Stroke* stroke, double strokeMinSize) -> std::unique_ptr<Stroke>;
    void resetRecognizer();

    RecognizedKind lastKind() const;

private:
    auto tryTriangle() -> std::unique_ptr<Stroke>;
    auto tryRectangle() -> std::unique_ptr<Stroke>;

    // function Stroke* tryArrow(); removed after commit a3f7a251282dcfea8b4de695f28ce52bf2035da2

    static void optimizePolygonal(const Point* pt, int nsides, int* breaks, Inertia* ss);

    int findPolygonal(const Point* pt, int start, int finish, int nsides, int* breaks, Inertia* ss);

    static bool isStrokeLargeEnough(Stroke* stroke, double strokeMinSize);

private:
    std::array<RecoSegment, MAX_POLYGON_SIDES + 1> queue{};
    int queueLength;

    Stroke* stroke;

    RecognizedKind kind = RecognizedKind::None;
};

namespace xoj::shape {
/**
 * @brief The live shape replacing a stroke the recogniser produced: a rectangle (sharp corners), a circle (an ellipse
 * shape) or a line, in the stroke's colour, width and line style, filled if the stroke is.
 * @param recognized The recogniser's result (closed polygon for a rectangle, sampled circle, two points for a line)
 * @return nullptr for the kinds that stay strokes (triangle, ...)
 */
auto fromRecognizedStroke(ShapeRecognizer::RecognizedKind kind, const Stroke& recognized) -> std::unique_ptr<Shape>;
}  // namespace xoj::shape
