#include "ShapeBinding.h"

#include <algorithm>  // for clamp
#include <cmath>      // for abs, atan2, cos, hypot, sin, sqrt
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits
#include <utility>    // for move
#include <vector>     // for vector

#include "util/Rectangle.h"  // for Rectangle

#include "Element.h"        // for Element
#include "Image.h"          // for Image
#include "Layer.h"          // for Layer
#include "Shape.h"          // for Shape
#include "ShapeGeometry.h"  // for OutlinePath, distanceToOutline, containsPoint
#include "TexImage.h"       // for TexImage
#include "Text.h"           // for Text

namespace xoj::shape {

namespace {
using P = xoj::util::Point<double>;

double cross(P a, P b) { return a.x * b.y - a.y * b.x; }

P unit(P v, P fallback) {
    double len = std::sqrt(v.x * v.x + v.y * v.y);
    if (len < 1e-12) {
        v = fallback;
        len = std::sqrt(v.x * v.x + v.y * v.y);
        if (len < 1e-12) {
            return {1, 0};
        }
    }
    return v / len;
}

/// Where the ray from the centre `c` along the unit vector `u` leaves the closed path. A closed shape is convex, so
/// it is the only crossing; the farthest one is taken for robustness. False for a degenerate path.
bool leaveAlong(const OutlinePath& path, P c, P u, P& out) {
    const size_t n = path.pts.size();
    double best = -1;
    for (size_t i = 0; i < n; ++i) {
        const P a = path.pts[i];
        const P e = path.pts[(i + 1) % n] - a;
        const double denom = cross(u, e);
        if (std::abs(denom) < 1e-12) {
            continue;
        }
        const P w = a - c;
        const double s = cross(w, e) / denom;
        const double k = cross(w, u) / denom;
        if (s >= 0 && k >= -1e-9 && k <= 1 + 1e-9 && s > best) {
            best = s;
        }
    }
    if (best < 0) {
        return false;
    }
    out = c + u * best;
    return true;
}

constexpr int BISECTION_STEPS = 48;

double signedArea(const std::vector<P>& pts) {
    const size_t n = pts.size();
    double area = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const P& a = pts[i];
        const P& b = pts[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    return 0.5 * area;
}

std::vector<P> cleanClosedPolygon(const OutlinePath& src) {
    std::vector<P> pts;
    pts.reserve(src.pts.size());
    for (const P& p: src.pts) {
        if (pts.empty() || std::hypot(p.x - pts.back().x, p.y - pts.back().y) >= 1e-12) {
            pts.push_back(p);
        }
    }
    while (pts.size() >= 2 && std::hypot(pts.back().x - pts.front().x, pts.back().y - pts.front().y) < 1e-12) {
        pts.pop_back();
    }
    return pts;
}

struct ClosestOutlineHit {
    P point;
    size_t edgeIndex = 0;
    bool atVertex = false;
    size_t vertexIndex = 0;
};

ClosestOutlineHit closestPointOnClosedPolygon(const std::vector<P>& pts, P query) {
    const size_t n = pts.size();
    double bestDistSq = std::numeric_limits<double>::infinity();
    ClosestOutlineHit best{pts[0], 0, true, 0};

    for (size_t i = 0; i < n; ++i) {
        const P a = pts[i];
        const P b = pts[(i + 1) % n];
        const P e = b - a;
        const double lenSq = e.x * e.x + e.y * e.y;
        double t = 0.0;
        if (lenSq > 1e-24) {
            t = std::clamp(((query.x - a.x) * e.x + (query.y - a.y) * e.y) / lenSq, 0.0, 1.0);
        }
        const P proj = a + e * t;
        const double dx = query.x - proj.x;
        const double dy = query.y - proj.y;
        const double distSq = dx * dx + dy * dy;
        if (distSq < bestDistSq) {
            bestDistSq = distSq;
            best.point = proj;
            best.edgeIndex = i;
            if (t <= 1e-9) {
                best.atVertex = true;
                best.vertexIndex = i;
            } else if (t >= 1.0 - 1e-9) {
                best.atVertex = true;
                best.vertexIndex = (i + 1) % n;
            } else {
                best.atVertex = false;
            }
        }
    }
    return best;
}

P rotate(P v, double angle) {
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

P stepOutwardToGap(const OutlinePath& path, P crossing, P dir, double want) {
    const auto gapAt = [&](double t) { return distanceToOutline(path, crossing + dir * t); };
    double lo = 0, hi = want;
    for (int i = 0; i < 64 && gapAt(hi) < want; ++i) {
        lo = hi;
        hi *= 2;
    }
    for (int i = 0; i < BISECTION_STEPS; ++i) {
        const double mid = (lo + hi) / 2;
        (gapAt(mid) < want ? lo : hi) = mid;
    }
    return crossing + dir * ((lo + hi) / 2);
}
std::optional<BindTargetGeometry> rectBindTargetGeometry(ShapeId id, const xoj::util::Matrix& m,
                                                         const xoj::util::Rectangle<double>& localRect, double pad) {
    if (id == 0 || !(localRect.width > 0.0 && localRect.height > 0.0)) {
        return std::nullopt;
    }
    const double x0 = localRect.x - pad;
    const double y0 = localRect.y - pad;
    const double x1 = localRect.x + localRect.width + pad;
    const double y1 = localRect.y + localRect.height + pad;
    const P c0 = m * P{x0, y0};
    const P c1 = m * P{x1, y0};
    const P c2 = m * P{x1, y1};
    const P c3 = m * P{x0, y1};
    const double halfWidth = std::hypot(c1.x - c0.x, c1.y - c0.y) * 0.5;
    const double halfHeight = std::hypot(c3.x - c0.x, c3.y - c0.y) * 0.5;
    if (!(halfWidth > 0.0 && halfHeight > 0.0)) {
        return std::nullopt;
    }
    const double angle = std::atan2(c1.y - c0.y, c1.x - c0.x);
    const P centre = (c0 + c2) * 0.5;
    OutlinePath path;
    path.closed = true;
    path.pts = {c0, c1, c2, c3};
    return BindTargetGeometry{id, std::move(path), centre, 0.0, halfWidth, halfHeight, angle};
}
}  // namespace

std::optional<BindTargetGeometry> bindTargetGeometry(const Element& e) {
    if (e.getType() == ELEMENT_SHAPE) {
        const auto& s = static_cast<const Shape&>(e);
        if (!s.isClosed() || s.getStyle().opacity <= 0.0 || s.getId() == 0) {
            return std::nullopt;
        }
        const auto outlinePtr = s.getOutline();
        if (outlinePtr->empty() || outlinePtr->front().pts.size() < 3) {
            return std::nullopt;
        }
        const auto& f = s.getFrame();
        return BindTargetGeometry{s.getId(),     outlinePtr->front(), f.centre, s.getStyle().width,
                                  f.width * 0.5, f.height * 0.5,      f.angle};
    }
    if (e.getType() == ELEMENT_TEXT) {
        const auto& t = static_cast<const Text&>(e);
        if (t.getText().empty() || t.getId() == 0) {
            return std::nullopt;
        }
        return rectBindTargetGeometry(t.getId(), t.getTransformation(), t.getEffectiveBounds(), TEXT_BINDING_PAD);
    }
    if (e.getType() == ELEMENT_TEXIMAGE) {
        const auto& tex = static_cast<const TexImage&>(e);
        if ((!tex.getPdf() && !tex.getImage()) || tex.getId() == 0) {
            return std::nullopt;
        }
        return rectBindTargetGeometry(tex.getId(), tex.getTransformation(), {{0, 0}, tex.getNaturalSize()},
                                      TEXT_BINDING_PAD);
    }
    if (e.getType() == ELEMENT_IMAGE) {
        const auto& img = static_cast<const Image&>(e);
        // Check hasNaturalSize() first so hover/fill never triggers lazy image decoding.
        if (!img.hasNaturalSize() || img.getId() == 0) {
            return std::nullopt;
        }
        return rectBindTargetGeometry(img.getId(), img.getTransformation(), {{0, 0}, img.getNaturalSize()}, 0.0);
    }
    return std::nullopt;
}

P computeAnchor(const Element& target, P cursorPos) {
    const auto geom = bindTargetGeometry(target);
    if (!geom || !(geom->halfWidth > 0.0 && geom->halfHeight > 0.0)) {
        return {0.0, 0.0};
    }
    const auto pts = cleanClosedPolygon(geom->outline);
    if (pts.size() < 3) {
        return {0.0, 0.0};
    }
    const auto hit = closestPointOnClosedPolygon(pts, cursorPos);
    const P local = rotate(hit.point - geom->centre, -geom->angle);
    return {local.x / geom->halfWidth, local.y / geom->halfHeight};
}

P anchoredBoundPoint(const Element& target, P anchor) {
    const auto geom = bindTargetGeometry(target);
    if (!geom || geom->outline.pts.size() < 3) {
        return anchor;
    }
    const auto pts = cleanClosedPolygon(geom->outline);
    if (pts.size() < 3) {
        return geom->centre;
    }
    const size_t n = pts.size();
    const P worldPos = geom->centre + rotate({anchor.x * geom->halfWidth, anchor.y * geom->halfHeight}, geom->angle);
    const auto hit = closestPointOnClosedPolygon(pts, worldPos);

    // Same winding convention as BindHighlight::expandOutline (y down: positive signed area is CW).
    const double orient = signedArea(pts) >= 0.0 ? 1.0 : -1.0;
    const auto edgeNormal = [&](size_t i) -> P {
        const P e = pts[(i + 1) % n] - pts[i];
        const double len = std::hypot(e.x, e.y);
        return {orient * e.y / len, -orient * e.x / len};
    };

    P normal;
    if (hit.atVertex) {
        const P nPrev = edgeNormal((hit.vertexIndex + n - 1) % n);
        const P nNext = edgeNormal(hit.vertexIndex);
        normal = unit(nPrev + nNext, hit.point - geom->centre);
    } else {
        normal = edgeNormal(hit.edgeIndex);
    }

    const double want = BINDING_GAP + geom->strokeWidth / 2.0;
    return stepOutwardToGap(geom->outline, hit.point, normal, want);
}

P boundPoint(const Element& target, P from, P fallbackDir) {
    const auto geom = bindTargetGeometry(target);
    if (!geom || geom->outline.pts.size() < 3) {
        return from;
    }
    const OutlinePath& path = geom->outline;
    const P centre = geom->centre;

    // Direction from the centre to the side the end lands on. Outside the target that is the side facing `from`;
    // inside, it is the far side. A convex outline is crossed once along it, so this is also where the ray from
    // `from` towards the centre crosses the outline.
    const bool inside = containsPoint(path, from);
    const P u = inside ? unit(centre - from, fallbackDir) : unit(from - centre, fallbackDir);

    P crossing;
    if (!leaveAlong(path, centre, u, crossing)) {
        return centre;
    }

    // Move out along the ray until the end is `want` from the outline. The distance to a convex shape only grows
    // along a ray that leaves it, so bisection finds the point; for a ray that meets a straight edge at an angle
    // this is further than `want` along the ray, which keeps the gap the same all round.
    const double want = BINDING_GAP + geom->strokeWidth / 2.0;
    return stepOutwardToGap(path, crossing, u, want);
}

P boundPoint(const Shape& target, P from, P fallbackDir) {
    return boundPoint(static_cast<const Element&>(target), from, fallbackDir);
}

namespace {
void fill(std::unordered_map<ShapeId, const Element*>& byId, const Element* e) {
    if (!e) {
        return;
    }
    if (const auto geom = bindTargetGeometry(*e)) {
        byId.emplace(geom->id, e);
    }
}

const Element* lookup(const std::unordered_map<ShapeId, const Element*>& byId, ShapeId id) {
    const auto it = byId.find(id);
    return it == byId.end() ? nullptr : it->second;
}
}  // namespace

LayerBindingTargets::LayerBindingTargets(const Layer& layer) {
    for (const Element* e: layer.getElementsView()) {
        fill(byId, e);
    }
}
const Element* LayerBindingTargets::find(ShapeId id) const { return lookup(byId, id); }

ElementBindingTargets::ElementBindingTargets(const std::vector<const Element*>& elements) {
    for (const Element* e: elements) {
        fill(byId, e);
    }
}
const Element* ElementBindingTargets::find(ShapeId id) const { return lookup(byId, id); }

bool reroute(Shape& linear, const BindingTargets& targets) {
    if (linear.isClosed()) {
        return false;
    }
    const auto& pts = linear.getPoints();
    const size_t n = pts.size();
    if (n < 2) {
        return false;
    }
    const auto resolve = [&](ShapeEnd end) -> const Element* {
        const ShapeId id = linear.getBinding(end).target;
        const Element* t = id == 0 ? nullptr : targets.find(id);
        return t && bindTargetGeometry(*t).has_value() ? t : nullptr;
    };
    const Element* startTarget = resolve(ShapeEnd::Start);
    const Element* endTarget = resolve(ShapeEnd::End);
    if (!startTarget && !endTarget) {
        return false;
    }

    std::vector<P> moved = pts;
    const auto& startAnchor = linear.getBinding(ShapeEnd::Start).anchor;
    const auto& endAnchor = linear.getBinding(ShapeEnd::End).anchor;
    if (startTarget && endTarget && n == 2) {
        const auto startGeom = bindTargetGeometry(*startTarget);
        const auto endGeom = bindTargetGeometry(*endTarget);
        moved.front() = startAnchor ? anchoredBoundPoint(*startTarget, *startAnchor) :
                                      boundPoint(*startTarget, endGeom->centre, {1, 0});
        moved.back() = endAnchor ? anchoredBoundPoint(*endTarget, *endAnchor) :
                                   boundPoint(*endTarget, startGeom->centre, {-1, 0});
    } else {
        if (startTarget) {
            moved.front() =
                    startAnchor ? anchoredBoundPoint(*startTarget, *startAnchor) : boundPoint(*startTarget, pts[1]);
        }
        if (endTarget) {
            moved.back() = endAnchor ? anchoredBoundPoint(*endTarget, *endAnchor) :
                                       boundPoint(*endTarget, pts[n - 2], {-1, 0});
        }
    }
    if (moved == pts) {
        return false;
    }
    linear.setPoints(std::move(moved));
    return true;
}

/// nullptr if it is no arrow or line with a binding
static Shape* asBound(Element& e) {
    if (e.getType() != ELEMENT_SHAPE) {
        return nullptr;
    }
    auto& s = static_cast<Shape&>(e);
    const bool bound = s.getBinding(ShapeEnd::Start).target != 0 || s.getBinding(ShapeEnd::End).target != 0;
    return bound && !s.isClosed() ? &s : nullptr;
}

Range rerouteBindings(Layer& layer, OldPoints* old) {
    // Most layers have none: do not collect the targets for them
    const auto& elements = layer.getElements();
    return std::any_of(elements.begin(), elements.end(), [](const ElementPtr& e) { return asBound(*e); }) ?
                   rerouteBindings(layer, LayerBindingTargets(layer), old) :
                   Range();
}

Range rerouteBindings(Layer& layer, const BindingTargets& targets, OldPoints* old) {
    Range changed;
    for (const ElementPtr& e: layer.getElements()) {
        Shape* s = asBound(*e);
        if (!s) {
            continue;
        }
        const Range before(s->getBoundingBox());
        auto points = old ? s->getPoints() : std::vector<P>();
        if (reroute(*s, targets)) {
            changed = changed.unite(before).unite(Range(s->getBoundingBox()));
            if (old) {
                old->emplace_back(s, std::move(points));
            }
        }
    }
    return changed;
}

void dropDormant(const std::vector<Shape*>& shapes, const BindingTargets& targets) {
    for (Shape* s: shapes) {
        if (!s || s->isClosed()) {
            continue;
        }
        for (const ShapeEnd end: {ShapeEnd::Start, ShapeEnd::End}) {
            const ShapeId id = s->getBinding(end).target;
            if (id != 0 && !targets.find(id)) {
                s->setBinding(end, {});
            }
        }
    }
}

}  // namespace xoj::shape
