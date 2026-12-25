#include "ShapeRecognizer.h"

#include <algorithm>  // for clamp
#include <cmath>      // for fabs, M_PI, atan2, sqrt
#include <cstddef>    // for size_t
#include <cstdint>    // for uint8_t
#include <iterator>   // for begin, next
#include <limits>     // for numeric_limits
#include <memory>     // for allocator...
#include <optional>   // for optional
#include <span>       // for span
#include <utility>    // for move
#include <vector>     // for vector

#include <glib.h>  // for g_message

#include "control/shaperecognizer/RecoSegment.h"            // for RecoSegment
#include "control/shaperecognizer/ShapeRecognizerConfig.h"  // for RDEBUG
#include "model/Point.h"                                    // for Point
#include "model/Shape.h"                                    // for Shape
#include "model/ShapeGeometry.h"                            // for Frame, fitFrame
#include "model/ShapeTypes.h"                               // for ShapeStyle, ShapeKind
#include "model/Stroke.h"                                   // for Stroke
#include "util/Color.h"                                     // for Color
#include "util/Point.h"                                     // for Point
#include "util/safe_casts.h"                                // for as_unsigned

#include "CircleRecognizer.h"  // for CircleRec...
#include "Inertia.h"           // for Inertia
#include "config-debug.h"      // for DEBUG_REC...

ShapeRecognizer::ShapeRecognizer() {
    resetRecognizer();
    this->stroke = nullptr;
    this->queueLength = 0;
}

ShapeRecognizer::~ShapeRecognizer() { resetRecognizer(); }

void ShapeRecognizer::resetRecognizer() {
    RDEBUG("reset");
    this->queue = {};
    this->queueLength = 0;
}

inline double dist2(const Point& P, const Point& Q) {
    const double dx = P.x - Q.x;
    const double dy = P.y - Q.y;
    return dx * dx + dy * dy;
}

auto ShapeRecognizer::tryTriangle() -> std::unique_ptr<Stroke> {
    // first, we need whole strokes to combine to 3 segments...
    if (this->queueLength < 3) {
        return nullptr;
    }

    RecoSegment* rs = &this->queue[as_unsigned(this->queueLength - 3)];
    if (rs->startpt != 0) {
        return nullptr;
    }

    /*
    Make segments be oriented so that, for every pair of neighbouring segments,
    the first segment points towards the second. This should make the polygon
    have all of its segments oriented either clockwise or counter-clockwise.

    The direction of any segment R is defined from P to Q where
    if R is not reversed then
        P is (x1,y1)
        Q is (x2,y2)
    else
        P is (x2,y2)
        Q is (x1,y1)
    */
    for (int i = 0; i <= 2; i++) {
        RecoSegment& r1 = rs[i];
        const RecoSegment& r2 = rs[(i + 1) % 3];

        const Point P(r1.x1, r1.y1);
        const Point Q(r1.x2, r1.y2);
        const Point R(r2.x1, r2.y1);
        const Point S(r2.x2, r2.y2);
        const double min_PR_PS = std::min(dist2(P, R), dist2(P, S));
        const double min_QR_QS = std::min(dist2(Q, R), dist2(Q, S));
        r1.reversed = min_PR_PS < min_QR_QS;
    }

    for (int i = 0; i <= 2; i++) {
        const RecoSegment& r1 = rs[i];
        const RecoSegment& r2 = rs[(i + 1) % 3];

        const double x1 = r1.reversed ? r1.x1 : r1.x2;
        const double y1 = r1.reversed ? r1.y1 : r1.y2;
        const double x2 = r2.reversed ? r2.x2 : r2.x1;
        const double y2 = r2.reversed ? r2.y2 : r2.y1;

        const double dist = hypot(x1 - x2, y1 - y2);
        if (dist > TRIANGLE_LINEAR_TOLERANCE * (r1.radius + r2.radius)) {
            return nullptr;
        }
        // The corner is where the two sides cross, which for (nearly) parallel sides is nowhere or far away
        if (std::fabs(std::sin(r2.angle - r1.angle)) < std::sin(TRIANGLE_MIN_CORNER_ANGLE)) {
            return nullptr;
        }
    }

    auto s = std::make_unique<Stroke>();
    s->applyStyleFrom(this->stroke);

    for (int i = 0; i <= 2; i++) {
        Point p = rs[i].calcEdgeIsect(&rs[(i + 1) % 3]);
        s->addPoint(p);
    }

    s->addPoint(s->getPoint(0));

    return s;
}

/**
 *  Test if segments form standard shapes
 */
auto ShapeRecognizer::tryRectangle() -> std::unique_ptr<Stroke> {
    // first, we need whole strokes to combine to 4 segments...
    if (this->queueLength < 4) {
        return nullptr;
    }

    RecoSegment* rs = &this->queue[as_unsigned(this->queueLength - 4)];
    if (rs->startpt != 0) {
        return nullptr;
    }

    // check edges make angles ~= Pi/2 and vertices roughly match
    double avgAngle = 0.;
    for (int i = 0; i <= 3; i++) {
        RecoSegment* r1 = &rs[i];
        RecoSegment* r2 = &rs[(i + 1) % 4];
        if (fabs(fabs(r1->angle - r2->angle) - M_PI / 2) > RECTANGLE_ANGLE_TOLERANCE) {
            return nullptr;
        }
        avgAngle += r1->angle;
        if (r2->angle > r1->angle) {
            avgAngle += (i + 1) * M_PI / 2;
        } else {
            avgAngle -= (i + 1) * M_PI / 2;
        }

        // test if r1 points away from r2 rather than towards it
        r1->reversed =
                ((r1->x2 - r1->x1) * (r2->xcenter - r1->xcenter) + (r1->y2 - r1->y1) * (r2->ycenter - r1->ycenter)) < 0;
    }
    for (int i = 0; i <= 3; i++) {
        RecoSegment* r1 = &rs[i];
        RecoSegment* r2 = &rs[(i + 1) % 4];
        double dist = hypot((r1->reversed ? r1->x1 : r1->x2) - (r2->reversed ? r2->x2 : r2->x1),
                            (r1->reversed ? r1->y1 : r1->y2) - (r2->reversed ? r2->y2 : r2->y1));
        if (dist > RECTANGLE_LINEAR_TOLERANCE * (r1->radius + r2->radius)) {
            return nullptr;
        }
    }

    // make a rectangle of the correct size and slope
    avgAngle = avgAngle / 4;
    if (fabs(avgAngle) < SLANT_TOLERANCE) {
        avgAngle = 0.;
    }

    if (fabs(avgAngle) > M_PI / 2 - SLANT_TOLERANCE) {
        avgAngle = M_PI / 2;
    }

    auto s = std::make_unique<Stroke>();
    s->applyStyleFrom(this->stroke);

    for (int i = 0; i <= 3; i++) {
        rs[i].angle = avgAngle + i * M_PI / 2;
    }

    for (int i = 0; i <= 3; i++) {
        Point p = rs[i].calcEdgeIsect(&rs[(i + 1) % 4]);
        s->addPoint(p);
    }

    s->addPoint(s->getPoint(0));

    return s;
}

/**
 * Check if something is a polygonal line with at most nsides sides.
 * [start, finish] (inclusive) specifies the range to operate on in the pt array.
 */
auto ShapeRecognizer::findPolygonal(const Point* pt, int start, int finish, int nsides, int* breaks, Inertia* ss)
        -> int {
    Inertia s;
    int i1 = 0, i2 = 0, n1 = 0, n2 = 0;

    if (finish == start) {
        return 0;  // no way
    }

    if (nsides <= 0) {
        return 0;
    }

    if (finish - start < 5) {
        nsides = 1;  // too small for a polygon
    }

    // look for a linear piece that's big enough
    int k = 0;
    for (; k < nsides; k++) {
        i1 = start + (k * (finish - start)) / nsides;
        i2 = start + ((k + 1) * (finish - start)) / nsides;
        s.calc(std::span<const Point>(pt + i1, pt + i2 + 1));
        if (s.det() < SEGMENT_MAX_DET) {
            break;
        }
    }
    if (k == nsides) {
        return 0;  // failed!
    }

    double det1{};
    double det2{};
    Inertia s1;
    Inertia s2;

    // grow the linear piece we found
    while (true) {
        if (i1 > start) {
            s1 = s;
            s1.increase(pt[i1 - 1], pt[i1], 1);
            det1 = s1.det();
        } else {
            det1 = 1.0;
        }

        if (i2 < finish) {
            s2 = s;
            s2.increase(pt[i2], pt[i2 + 1], 1);
            det2 = s2.det();
        } else {
            det2 = 1.0;
        }

        if (det1 < det2 && det1 < SEGMENT_MAX_DET) {
            i1--;
            s = s1;
        } else if (det2 < det1 && det2 < SEGMENT_MAX_DET) {
            i2++;
            s = s2;
        } else {
            break;
        }
    }

    if (i1 > start) {
        n1 = findPolygonal(pt, start, i1, (i2 == finish) ? (nsides - 1) : (nsides - 2), breaks, ss);
        if (n1 == 0) {
            return 0;  // it doesn't work
        }
    } else {
        n1 = 0;
    }

    breaks[n1] = i1;
    breaks[n1 + 1] = i2;
    ss[n1] = s;

    if (i2 < finish) {
        n2 = findPolygonal(pt, i2, finish, nsides - n1 - 1, breaks + n1 + 1, ss + n1 + 1);
        if (n2 == 0) {
            return 0;
        }
    } else {
        n2 = 0;
    }

    return n1 + n2 + 1;
}

/**
 * Improve on the polygon found by find_polygonal()
 */
void ShapeRecognizer::optimizePolygonal(const Point* pt, int nsides, int* breaks, Inertia* ss) {
    for (int i = 1; i < nsides; i++) {
        // optimize break between sides i and i+1
        double cost = ss[i - 1].det() * ss[i - 1].det() + ss[i].det() * ss[i].det();
        Inertia s1 = ss[i - 1];
        Inertia s2 = ss[i];
        bool improved = false;
        while (breaks[i] > breaks[i - 1] + 1) {
            // try moving the break to the left
            s1.increase(pt[breaks[i] - 1], pt[breaks[i] - 2], -1);
            s2.increase(pt[breaks[i] - 1], pt[breaks[i] - 2], 1);
            double newcost = s1.det() * s1.det() + s2.det() * s2.det();

            if (newcost >= cost) {
                break;
            }

            improved = true;
            cost = newcost;
            breaks[i]--;
            ss[i - 1] = s1;
            ss[i] = s2;
        }

        if (improved) {
            continue;
        }

        s1 = ss[i - 1];
        s2 = ss[i];
        while (breaks[i] < breaks[i + 1] - 1) {
            // try moving the break to the right
            s1.increase(pt[breaks[i]], pt[breaks[i] + 1], 1);
            s2.increase(pt[breaks[i]], pt[breaks[i] + 1], -1);

            double newcost = s1.det() * s1.det() + s2.det() * s2.det();
            if (newcost >= cost) {
                break;
            }

            cost = newcost;
            breaks[i]++;
            ss[i - 1] = s1;
            ss[i] = s2;
        }
    }
}

/**
 * Determine if a particular stroke is large enough as to make a shape out of it
 */
auto ShapeRecognizer::isStrokeLargeEnough(Stroke* stroke, double strokeMinSize) -> bool {
    if (stroke->getPointCount() < 3) {
        return false;
    }

    auto rect = stroke->getSnappedBounds();
    return std::hypot(rect.width, rect.height) >= strokeMinSize;
}

/**
 * The main pattern recognition function
 */
auto ShapeRecognizer::recognizePatterns(Stroke* stroke, double strokeMinSize) -> std::unique_ptr<Stroke> {
    this->stroke = stroke;
    this->kind = RecognizedKind::None;

    if (!isStrokeLargeEnough(stroke, strokeMinSize)) {
        return nullptr;
    }

    Inertia ss[4];
    int brk[5] = {0};

    // first see if it's a polygon
    int n = findPolygonal(stroke->getPoints(), 0, static_cast<int>(stroke->getPointCount()) - 1, MAX_POLYGON_SIDES, brk,
                          ss);
    if (n > 0) {
        optimizePolygonal(stroke->getPoints(), n, brk, ss);
#ifdef DEBUG_RECOGNIZER
        g_message("--");
        g_message("ShapeReco:: Polygon, %d edges:", n);
        for (int i = 0; i < n; i++) {
            g_message("ShapeReco::      %d-%d (M=%.0f, det=%.4f)", brk[i], brk[i + 1], ss[i].getMass(), ss[i].det());
        }
        g_message("--");
#endif
        // update recognizer segment queue (most recent at end)
        while (n + queueLength > MAX_POLYGON_SIDES) {
            // remove oldest polygonal stroke
            int i = 1;
            while (i < queueLength && queue[as_unsigned(i)].startpt != 0) {
                i++;
            }
            queueLength -= i;
            std::move(std::next(begin(queue), i), std::next(begin(queue), i + queueLength), begin(queue));
        }

        RDEBUG("Queue now has %i + %i edges", this->queueLength, n);

        RecoSegment* rs = &this->queue[as_unsigned(this->queueLength)];
        this->queueLength += n;

        for (int i = 0; i < n; i++) {
            rs[i].startpt = brk[i];
            rs[i].endpt = brk[i + 1];
            rs[i].calcSegmentGeometry(stroke->getPoints(), brk[i], brk[i + 1], ss + i);
        }

        if (auto result = tryTriangle(); result != nullptr) {
            RDEBUG("return triangle");
            this->kind = RecognizedKind::Triangle;
            resetRecognizer();
            return result;
        }
        if (auto result = tryRectangle(); result != nullptr) {
            RDEBUG("return rectangle");
            this->kind = RecognizedKind::Rectangle;
            resetRecognizer();
            return result;
        }

        // Removed complicated recognition in commit 5494bd002050182cde3af70bd1924f4062579be5

        if (n == 1 && ss->det() < LINE_MAX_DET)  // current stroke is a line
        {
            bool aligned = true;
            if (fabs(rs->angle) < SLANT_TOLERANCE)  // nearly horizontal
            {
                rs->angle = 0.0;
                rs->y1 = rs->y2 = rs->ycenter;
            } else if (fabs(rs->angle) > M_PI / 2 - SLANT_TOLERANCE) {  // nearly vertical
                rs->angle = (rs->angle > 0) ? (M_PI / 2) : (-M_PI / 2);
                rs->x1 = rs->x2 = rs->xcenter;
            } else {
                aligned = false;
            }

            auto s = std::make_unique<Stroke>();
            s->applyStyleFrom(this->stroke);

            if (aligned) {
                s->addPoint(Point(rs->x1, rs->y1));
                s->addPoint(Point(rs->x2, rs->y2));
            } else {
                const Point P(rs->x1, rs->y1);
                const Point Q(rs->x2, rs->y2);

                const auto& points = stroke->getPointVector();
                const Point& last = points.back();

                const double dx = Q.x - P.x;
                const double dy = Q.y - P.y;
                const double num = dy * last.x - dx * last.y + Q.x * P.y - Q.y * P.x;
                const double num2 = num * num;
                const double den2 = dy * dy + dx * dx;
                const double dist2 = num2 / den2;

                if (dist2 < LINE_POINT_DIST2_THRESHOLD) {
                    s->addPoint(P);
                    s->addPoint(Q);
                } else {
                    s->addPoint(Point(points.front().x, points.front().y));
                    s->addPoint(Point(points.back().x, points.back().y));
                }
            }

            RDEBUG("return line");
            this->kind = RecognizedKind::Line;
            return s;
        }
    }

    // not a polygon: maybe a circle ?
    auto s = CircleRecognizer::recognize(stroke);
    if (s) {
        RDEBUG("return circle");
        this->kind = RecognizedKind::Circle;
        return s;
    }

    return nullptr;
}

auto ShapeRecognizer::lastKind() const -> RecognizedKind { return this->kind; }

namespace {
using P = xoj::util::Point<double>;

auto styleOf(const Stroke& s) -> ShapeStyle {
    ShapeStyle style;
    style.width = s.getWidth();
    style.lineStyle = s.getLineStyle();
    if (s.getFill() != -1) {
        Color fill = s.getColor();
        fill.alpha = static_cast<uint8_t>(std::clamp(s.getFill(), 0, 255));
        style.fill = fill;
    }
    // Hand-drawn rectangles were sharp before they became shapes
    style.corners = ShapeCorners::Sharp;
    return style;
}

/// The distinct points of a closed polygon (the last point repeats the first)
auto openRing(const std::vector<Point>& pts) -> std::vector<P> {
    std::vector<P> res;
    res.reserve(pts.size());
    for (const auto& p: pts) {
        res.emplace_back(p.x, p.y);
    }
    if (res.size() > 1 && res.front().distance(res.back()) < 1e-6) {
        res.pop_back();
    }
    return res;
}

auto rectangleFrame(const std::vector<P>& c) -> std::optional<xoj::shape::Frame> {
    if (c.size() != 4) {
        return std::nullopt;
    }
    // Start at the corner whose next edge is the most horizontal one going right, so that an axis-aligned rectangle
    // gets angle 0
    size_t first = 0;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < 4; ++i) {
        const P e = c[(i + 1) % 4] - c[i];
        const double a = std::abs(std::atan2(e.y, e.x));
        if (a < best - 1e-12) {
            best = a;
            first = i;
        }
    }
    return xoj::shape::fitFrame({c[first], c[(first + 1) % 4], c[(first + 2) % 4], c[(first + 3) % 4]});
}

/// The recogniser samples the circle evenly: the mean is the centre and the mean square offset is r²/2 on each axis
/// (also after a non-uniform scale from grid snapping, which makes it an ellipse)
auto circleFrame(const std::vector<P>& pts) -> std::optional<xoj::shape::Frame> {
    if (pts.size() < 3) {
        return std::nullopt;
    }
    P centre{0, 0};
    for (const auto& p: pts) {
        centre += p;
    }
    centre = centre / static_cast<double>(pts.size());
    double sx = 0, sy = 0;
    for (const auto& p: pts) {
        sx += (p.x - centre.x) * (p.x - centre.x);
        sy += (p.y - centre.y) * (p.y - centre.y);
    }
    const double n = static_cast<double>(pts.size());
    xoj::shape::Frame f;
    f.centre = centre;
    f.width = 2 * std::sqrt(2 * sx / n);
    f.height = 2 * std::sqrt(2 * sy / n);
    return f;
}
}  // namespace

auto xoj::shape::fromRecognizedStroke(ShapeRecognizer::RecognizedKind kind, const Stroke& recognized)
        -> std::unique_ptr<Shape> {
    const auto& pts = recognized.getPointVector();
    switch (kind) {
        case ShapeRecognizer::RecognizedKind::Rectangle:
            if (auto f = rectangleFrame(openRing(pts))) {
                return Shape::makeClosed(ShapeKind::Rectangle, *f, recognized.getColor(), styleOf(recognized));
            }
            return nullptr;
        case ShapeRecognizer::RecognizedKind::Circle:
            if (auto f = circleFrame(openRing(pts))) {
                return Shape::makeClosed(ShapeKind::Ellipse, *f, recognized.getColor(), styleOf(recognized));
            }
            return nullptr;
        case ShapeRecognizer::RecognizedKind::Line: {
            if (pts.size() < 2) {
                return nullptr;
            }
            std::vector<P> ends{{pts.front().x, pts.front().y}, {pts.back().x, pts.back().y}};
            ShapeStyle style = styleOf(recognized);
            style.fill.reset();
            return Shape::makeLinear(ShapeKind::Line, std::move(ends), recognized.getColor(), style);
        }
        default:
            return nullptr;
    }
}
