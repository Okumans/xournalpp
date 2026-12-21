#include "ShapeGeometry.h"

#include <algorithm>  // for min
#include <cmath>      // for cos, sin, atan2, hypot, M_PI
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits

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
}  // namespace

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

auto linearOutline(const std::vector<P>& pts, ArrowHead start, ArrowHead end, double strokeWidth)
        -> std::vector<OutlinePath> {
    std::vector<OutlinePath> res;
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
