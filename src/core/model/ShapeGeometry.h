/*
 * Xournal++
 *
 * Outline geometry of live shapes
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>   // for array
#include <vector>  // for vector

#include "util/Point.h"  // for Point

#include "ShapeTypes.h"  // for ShapeKind, ShapeCorners, ArrowHead

namespace xoj::shape {
using P = xoj::util::Point<double>;

/// Frame of a closed shape. The angle is in radians.
struct Frame {
    P centre;
    double width = 0, height = 0, angle = 0;

    bool operator==(const Frame&) const = default;

    /// False if a number of it is damaged, see Point::isPlace()
    bool hasPlace() const;
};

struct OutlinePath {
    std::vector<P> pts;
    bool closed = false;
    bool fillable = false;
};

struct CubicBezier {
    P p0, c1, c2, p3;
};

/// Centripetal Catmull-Rom (alpha = 0.5) cubic Bézier segments through `pts`, with reflected phantom endpoints.
auto catmullRomSegments(const std::vector<P>& pts) -> std::vector<CubicBezier>;
P evalCubicBezier(const CubicBezier& b, double t);
P cubicBezierMidpoint(const CubicBezier& b);
/// Adaptive de Casteljau flattening of a cubic Bézier segment (max depth 8)
std::vector<P> flattenCubicBezier(const CubicBezier& b, double tolerance = 0.25);

/// Outline of a closed shape (closed = true, fillable = true)
auto closedOutline(ShapeKind kind, const Frame& frame, ShapeCorners corners) -> OutlinePath;

/// [0] = body (open), then one path per arrow head
auto linearOutline(const std::vector<P>& pts, ArrowHead start, ArrowHead end, double strokeWidth,
                   PathMode pathMode = PathMode::Sharp) -> std::vector<OutlinePath>;

/// TL, TR, BR, BL after rotation
auto frameCorners(const Frame& frame) -> std::array<P, 4>;
/// Inverse of frameCorners. Skew is dropped.
auto fitFrame(const std::array<P, 4>& corners) -> Frame;

double distanceToOutline(const OutlinePath& path, P p);
double distanceToOutline(const std::vector<OutlinePath>& paths, P p);
/// Even-odd rule
bool containsPoint(const OutlinePath& closedPath, P p);
}  // namespace xoj::shape

/// Everything a gesture can change in the geometry of one shape, to put it back exactly (undo, cancel). A closed shape
/// has a frame, a linear one points and bindings; the other half stays default. The bindings are ids: they are
/// resolved when the geometry is applied and when a bound end is derived, never held as pointers.
struct ShapeGeometry {
    xoj::shape::Frame frame;
    std::vector<xoj::util::Point<double>> points;
    /// Indexed by ShapeEnd
    std::array<ShapeBinding, 2> bindings{};

    bool operator==(const ShapeGeometry&) const = default;
};
