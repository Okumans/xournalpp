#include "ShapeGeometry.h"

#include <algorithm>  // for min, max, clamp
#include <cmath>      // for cos, sin, atan2, hypot, sqrt, M_PI
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits

#include "Point.h"  // for Point

namespace xoj::shape {
namespace {
constexpr double kRoundRatio = 0.25;
constexpr int kRectArcSegments = 8;
constexpr int kDiamondArcSegments = 6;
constexpr int kEllipsePoints = 64;
constexpr int kDotPoints = 16;

P rotate(P v, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

std::vector<P> roundedRectangle(double hw, double hh) {
    const double r = std::min(2 * hw, 2 * hh) * kRoundRatio;
    // Arc centres and the start angle of each corner, clockwise (y down): TL, TR, BR, BL
    const P centres[4] = {{-hw + r, -hh + r}, {hw - r, -hh + r}, {hw - r, hh - r}, {-hw + r, hh - r}};
    const double starts[4] = {M_PI, 1.5 * M_PI, 0, 0.5 * M_PI};
    std::vector<P> pts;
    pts.reserve(4 * (kRectArcSegments + 1));
    for (int c = 0; c < 4; ++c) {
        for (int i = 0; i <= kRectArcSegments; ++i) {
            const double a = starts[c] + (M_PI / 2) * i / kRectArcSegments;
            pts.emplace_back(centres[c].x + r * std::cos(a), centres[c].y + r * std::sin(a));
        }
    }
    return pts;
}

std::vector<P> roundedDiamond(double hw, double hh) {
    const P v[4] = {{0, -hh}, {hw, 0}, {0, hh}, {-hw, 0}};
    std::vector<P> pts;
    pts.reserve(4 * (kDiamondArcSegments + 1));
    for (int c = 0; c < 4; ++c) {
        const P prev = v[(c + 3) % 4], next = v[(c + 1) % 4];
        const P a = v[c] + (prev - v[c]) * kRoundRatio;
        const P b = v[c] + (next - v[c]) * kRoundRatio;
        for (int i = 0; i <= kDiamondArcSegments; ++i) {
            const double t = static_cast<double>(i) / kDiamondArcSegments;
            const double u = 1 - t;
            pts.emplace_back(u * u * a.x + 2 * u * t * v[c].x + t * t * b.x,
                             u * u * a.y + 2 * u * t * v[c].y + t * t * b.y);
        }
    }
    return pts;
}

/// Arrow head size and opening angle (half the opening), as chosen by four slimness regimes
struct HeadSize {
    double dist;
    double delta;
};

HeadSize headSize(double lineLength, double strokeWidth, bool doubleEnded) {
    const double slimness = lineLength / strokeWidth;

    // an appropriate opening angle 2*delta is Pi/3 radians for an arrow shape
    double delta = M_PI / 6.0;
    // We use different slimness regimes for proper sizing:
    const double THICK1 = 7, THICK3 = 1.6;
    const double LENGTH2 = 0.4, LENGTH4 = (doubleEnded ? 0.5 : 0.8);
    // set up the size of the arrow head to be THICK1 x the thickness of the line
    double arrowDist = strokeWidth * THICK1;
    // but not too large compared to the line length
    if (slimness >= THICK1 / LENGTH2) {
        // arrow head is not too long compared to the line length (regime 1)
    } else if (slimness >= THICK3 / LENGTH2) {
        // arrow head is not too short compared to the thickness (regime 2)
        arrowDist = lineLength * LENGTH2;
    } else if (slimness >= THICK3 / LENGTH4) {
        // arrow head is not too thick compared to the line length (regime 3)
        arrowDist = strokeWidth * THICK3;
        // help visibility by widening the angle
        delta = (1 + (slimness - THICK3 / LENGTH2) / (THICK3 / LENGTH4 - THICK3 / LENGTH2)) * M_PI / 6.0;
        // which allows to shorten the tips and keep the horizonzal distance
        arrowDist *= std::sin(M_PI / 6.0) / std::sin(delta);
    } else {
        // shrinking down gracefully (regime 4)
        arrowDist = lineLength * LENGTH4;
        delta = M_PI / 3.0;
        arrowDist *= std::sin(M_PI / 6.0) / std::sin(M_PI / 3.0);
    }
    return {arrowDist, delta};
}

/// Head at `tip`; `angle` is the direction of the line pointing towards the tip
OutlinePath makeHead(ArrowHead head, P tip, double angle, HeadSize size, double strokeWidth) {
    OutlinePath path;
    const P dir(std::cos(angle), std::sin(angle));
    switch (head) {
        case ArrowHead::Arrow:
        case ArrowHead::Triangle: {
            const P l1 = tip - rotate(dir, size.delta) * size.dist;
            const P l2 = tip - rotate(dir, -size.delta) * size.dist;
            if (head == ArrowHead::Arrow) {
                path.pts = {l1, tip, l2};
            } else {
                path.pts = {tip, l1, l2};
                path.closed = true;
                path.fillable = true;
            }
            break;
        }
        case ArrowHead::Dot: {
            const double r = 1.5 * strokeWidth;
            for (int i = 0; i < kDotPoints; ++i) {
                const double a = 2 * M_PI * i / kDotPoints;
                path.pts.emplace_back(tip.x + r * std::cos(a), tip.y + r * std::sin(a));
            }
            path.closed = true;
            path.fillable = true;
            break;
        }
        case ArrowHead::Bar: {
            const P normal(-dir.y, dir.x);
            path.pts = {tip + normal * (2 * strokeWidth), tip - normal * (2 * strokeWidth)};
            break;
        }
        case ArrowHead::None:
            break;
    }
    return path;
}

double distanceToSegment(P p, P a, P b) {
    const P ab = b - a;
    const double len2 = ab.x * ab.x + ab.y * ab.y;
    double t = 0;
    if (len2 > 0) {
        t = std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2, 0.0, 1.0);
    }
    return p.distance(a + ab * t);
}

constexpr int kFlattenMaxDepth = 8;

void flattenRecursive(const CubicBezier& b, double tolerance, int depth, std::vector<P>& out) {
    if (depth >= kFlattenMaxDepth ||
        (distanceToSegment(b.c1, b.p0, b.p3) <= tolerance && distanceToSegment(b.c2, b.p0, b.p3) <= tolerance)) {
        out.push_back(b.p3);
        return;
    }
    const P p01 = (b.p0 + b.c1) * 0.5;
    const P p12 = (b.c1 + b.c2) * 0.5;
    const P p23 = (b.c2 + b.p3) * 0.5;
    const P p012 = (p01 + p12) * 0.5;
    const P p123 = (p12 + p23) * 0.5;
    const P p0123 = (p012 + p123) * 0.5;
    flattenRecursive({b.p0, p01, p012, p0123}, tolerance, depth + 1, out);
    flattenRecursive({p0123, p123, p23, b.p3}, tolerance, depth + 1, out);
}

double tangentAngle(P dir, const std::vector<P>& samples, bool fromStart) {
    if (dir.x * dir.x + dir.y * dir.y > 1e-18) {
        return std::atan2(dir.y, dir.x);
    }
    if (fromStart) {
        for (size_t i = 1; i < samples.size(); ++i) {
            const P d = samples[0] - samples[i];
            if (d.x * d.x + d.y * d.y > 1e-18) {
                return std::atan2(d.y, d.x);
            }
        }
    } else {
        for (size_t i = samples.size() - 1; i-- > 0;) {
            const P d = samples.back() - samples[i];
            if (d.x * d.x + d.y * d.y > 1e-18) {
                return std::atan2(d.y, d.x);
            }
        }
    }
    return 0.0;
}
}  // namespace

bool Frame::hasPlace() const {
    return Point::isPlace(centre.x, centre.y) && Point::isPlace(width, height) && std::isfinite(angle);
}

auto catmullRomSegments(const std::vector<P>& pts) -> std::vector<CubicBezier> {
    std::vector<CubicBezier> segs;
    const size_t n = pts.size();
    if (n < 2) {
        return segs;
    }
    if (n == 2) {
        const P d = (pts[1] - pts[0]) / 3.0;
        segs.push_back({pts[0], pts[0] + d, pts[1] - d, pts[1]});
        return segs;
    }
    segs.reserve(n - 1);
    for (size_t i = 0; i + 1 < n; ++i) {
        const P p0 = (i == 0) ? (pts[0] * 2.0 - pts[1]) : pts[i - 1];
        const P p1 = pts[i];
        const P p2 = pts[i + 1];
        const P p3 = (i + 2 == n) ? (pts[n - 1] * 2.0 - pts[n - 2]) : pts[i + 2];

        const double d01 = p0.distance(p1);
        const double d12 = p1.distance(p2);
        const double d23 = p2.distance(p3);
        if (d12 < 1e-9) {
            segs.push_back({p1, p1, p2, p2});
            continue;
        }
        const double t01 = std::sqrt(std::max(d01, 1e-12));
        const double t12 = std::sqrt(d12);
        const double t23 = std::sqrt(std::max(d23, 1e-12));
        const P m1 = (d01 < 1e-9) ? (p2 - p1) : (((p1 - p0) / t01 - (p2 - p0) / (t01 + t12) + (p2 - p1) / t12) * t12);
        const P m2 = (d23 < 1e-9) ? (p2 - p1) : (((p2 - p1) / t12 - (p3 - p1) / (t12 + t23) + (p3 - p2) / t23) * t12);
        segs.push_back({p1, p1 + m1 / 3.0, p2 - m2 / 3.0, p2});
    }
    return segs;
}

P evalCubicBezier(const CubicBezier& b, double t) {
    const double u = 1.0 - t;
    const double b0 = u * u * u;
    const double b1 = 3.0 * u * u * t;
    const double b2 = 3.0 * u * t * t;
    const double b3 = t * t * t;
    return {b0 * b.p0.x + b1 * b.c1.x + b2 * b.c2.x + b3 * b.p3.x,
            b0 * b.p0.y + b1 * b.c1.y + b2 * b.c2.y + b3 * b.p3.y};
}

P cubicBezierMidpoint(const CubicBezier& b) { return evalCubicBezier(b, 0.5); }

std::vector<P> flattenCubicBezier(const CubicBezier& b, double tolerance) {
    std::vector<P> out;
    out.push_back(b.p0);
    flattenRecursive(b, tolerance, 0, out);
    return out;
}

auto closedOutline(ShapeKind kind, const Frame& f, ShapeCorners corners) -> OutlinePath {
    const double hw = f.width / 2, hh = f.height / 2;
    std::vector<P> local;
    switch (kind) {
        case ShapeKind::Diamond:
            if (corners == ShapeCorners::Round) {
                local = roundedDiamond(hw, hh);
            } else {
                local = {{0, -hh}, {hw, 0}, {0, hh}, {-hw, 0}};
            }
            break;
        case ShapeKind::Ellipse:
            local.reserve(kEllipsePoints);
            for (int i = 0; i < kEllipsePoints; ++i) {
                const double a = 2 * M_PI * i / kEllipsePoints;
                local.emplace_back(hw * std::cos(a), hh * std::sin(a));
            }
            break;
        case ShapeKind::Rectangle:
        default:
            if (corners == ShapeCorners::Round) {
                local = roundedRectangle(hw, hh);
            } else {
                local = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
            }
            break;
    }
    OutlinePath out;
    out.closed = true;
    out.fillable = true;
    out.pts.reserve(local.size());
    for (const P& q: local) {
        out.pts.push_back(f.centre + rotate(q, f.angle));
    }
    return out;
}

auto linearOutline(const std::vector<P>& pts, ArrowHead start, ArrowHead end, double strokeWidth, PathMode pathMode)
        -> std::vector<OutlinePath> {
    std::vector<OutlinePath> res;
    if (pathMode == PathMode::Curved && pts.size() >= 3) {
        const auto segs = catmullRomSegments(pts);
        OutlinePath body;
        for (size_t i = 0; i < segs.size(); ++i) {
            auto flat = flattenCubicBezier(segs[i]);
            if (i == 0) {
                body.pts.insert(body.pts.end(), flat.begin(), flat.end());
            } else if (flat.size() > 1) {
                body.pts.insert(body.pts.end(), flat.begin() + 1, flat.end());
            }
        }
        double length = 0;
        for (size_t i = 1; i < body.pts.size(); ++i) {
            length += body.pts[i - 1].distance(body.pts[i]);
        }
        res.push_back(std::move(body));
        if (length <= 0 || strokeWidth <= 0) {
            return res;
        }
        const HeadSize size = headSize(length, strokeWidth, start != ArrowHead::None && end != ArrowHead::None);
        if (start != ArrowHead::None) {
            const double angle = tangentAngle(segs.front().p0 - segs.front().c1, res.front().pts, true);
            res.push_back(makeHead(start, pts.front(), angle, size, strokeWidth));
        }
        if (end != ArrowHead::None) {
            const double angle = tangentAngle(segs.back().p3 - segs.back().c2, res.front().pts, false);
            res.push_back(makeHead(end, pts.back(), angle, size, strokeWidth));
        }
        return res;
    }

    res.push_back(OutlinePath{pts, false, false});
    if (pts.size() < 2) {
        return res;
    }
    double length = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        length += pts[i - 1].distance(pts[i]);
    }
    if (length <= 0 || strokeWidth <= 0) {
        return res;
    }
    const HeadSize size = headSize(length, strokeWidth, start != ArrowHead::None && end != ArrowHead::None);

    auto dirAngle = [](P from, P to) { return std::atan2(to.y - from.y, to.x - from.x); };
    if (start != ArrowHead::None) {
        // Pointing away from the line
        res.push_back(makeHead(start, pts.front(), dirAngle(pts[1], pts[0]), size, strokeWidth));
    }
    if (end != ArrowHead::None) {
        res.push_back(makeHead(end, pts.back(), dirAngle(pts[pts.size() - 2], pts.back()), size, strokeWidth));
    }
    return res;
}

auto frameCorners(const Frame& f) -> std::array<P, 4> {
    const double hw = f.width / 2, hh = f.height / 2;
    const P local[4] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    std::array<P, 4> res;
    for (size_t i = 0; i < 4; ++i) {
        res[i] = f.centre + rotate(local[i], f.angle);
    }
    return res;
}

auto fitFrame(const std::array<P, 4>& c) -> Frame {
    Frame f;
    f.centre = (c[0] + c[1] + c[2] + c[3]) / 4.0;
    f.width = c[0].distance(c[1]);
    f.height = c[0].distance(c[3]);
    f.angle = std::atan2(c[1].y - c[0].y, c[1].x - c[0].x);
    return f;
}

double distanceToOutline(const OutlinePath& path, P p) {
    double best = std::numeric_limits<double>::infinity();
    const size_t n = path.pts.size();
    if (n == 1) {
        best = std::min(best, p.distance(path.pts[0]));
    }
    for (size_t i = 1; i < n; ++i) {
        best = std::min(best, distanceToSegment(p, path.pts[i - 1], path.pts[i]));
    }
    if (path.closed && n > 2) {
        best = std::min(best, distanceToSegment(p, path.pts[n - 1], path.pts[0]));
    }
    return best;
}

double distanceToOutline(const std::vector<OutlinePath>& paths, P p) {
    double best = std::numeric_limits<double>::infinity();
    for (const OutlinePath& path: paths) {
        best = std::min(best, distanceToOutline(path, p));
    }
    return best;
}

bool containsPoint(const OutlinePath& path, P p) {
    bool inside = false;
    const size_t n = path.pts.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const P a = path.pts[i], b = path.pts[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return inside;
}
}  // namespace xoj::shape
