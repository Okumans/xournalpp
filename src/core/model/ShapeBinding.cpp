#include "ShapeBinding.h"

#include <cmath>    // for abs, sqrt
#include <cstddef>  // for size_t
#include <utility>  // for move

#include "util/Rectangle.h"  // for Rectangle

#include "Element.h"        // for Element
#include "Layer.h"          // for Layer
#include "Shape.h"          // for Shape
#include "ShapeGeometry.h"  // for OutlinePath, distanceToOutline, containsPoint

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
}  // namespace

P boundPoint(const Shape& target, P from, P fallbackDir) {
    if (!target.isClosed()) {
        return from;
    }
    const auto outlinePtr = target.getOutline();
    if (outlinePtr->empty() || outlinePtr->front().pts.size() < 3) {
        return from;
    }
    const OutlinePath& path = outlinePtr->front();
    const P centre = target.getFrame().centre;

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
    const double want = BINDING_GAP + target.getStyle().width / 2.0;
    const std::vector<OutlinePath> paths{path};
    const auto gapAt = [&](double t) { return distanceToOutline(paths, crossing + u * t); };
    double lo = 0, hi = want;
    for (int i = 0; i < 64 && gapAt(hi) < want; ++i) {
        lo = hi;
        hi *= 2;
    }
    for (int i = 0; i < BISECTION_STEPS; ++i) {
        const double mid = (lo + hi) / 2;
        (gapAt(mid) < want ? lo : hi) = mid;
    }
    return crossing + u * ((lo + hi) / 2);
}

namespace {
void fill(std::unordered_map<ShapeId, const Shape*>& byId, const Element* e) {
    if (!e || e->getType() != ELEMENT_SHAPE) {
        return;
    }
    const auto* s = static_cast<const Shape*>(e);
    if (s->isClosed() && s->getStyle().opacity > 0.0 && s->getId() != 0) {
        byId.emplace(s->getId(), s);
    }
}

const Shape* lookup(const std::unordered_map<ShapeId, const Shape*>& byId, ShapeId id) {
    const auto it = byId.find(id);
    return it == byId.end() ? nullptr : it->second;
}
}  // namespace

LayerBindingTargets::LayerBindingTargets(const Layer& layer) {
    for (const Element* e: layer.getElementsView()) {
        fill(byId, e);
    }
}
const Shape* LayerBindingTargets::find(ShapeId id) const { return lookup(byId, id); }

ElementBindingTargets::ElementBindingTargets(const std::vector<const Element*>& elements) {
    for (const Element* e: elements) {
        fill(byId, e);
    }
}
const Shape* ElementBindingTargets::find(ShapeId id) const { return lookup(byId, id); }

bool reroute(Shape& linear, const BindingTargets& targets) {
    if (linear.isClosed()) {
        return false;
    }
    const auto& pts = linear.getPoints();
    const size_t n = pts.size();
    if (n < 2) {
        return false;
    }
    const auto resolve = [&](ShapeEnd end) -> const Shape* {
        const ShapeId id = linear.getBinding(end).target;
        const Shape* t = id == 0 ? nullptr : targets.find(id);
        return t && t->isClosed() ? t : nullptr;
    };
    const Shape* startTarget = resolve(ShapeEnd::Start);
    const Shape* endTarget = resolve(ShapeEnd::End);
    if (!startTarget && !endTarget) {
        return false;
    }

    std::vector<P> moved = pts;
    if (startTarget && endTarget && n == 2) {
        const P startCentre = startTarget->getFrame().centre;
        const P endCentre = endTarget->getFrame().centre;
        moved.front() = boundPoint(*startTarget, endCentre, {1, 0});
        moved.back() = boundPoint(*endTarget, startCentre, {-1, 0});
    } else {
        if (startTarget) {
            moved.front() = boundPoint(*startTarget, pts[1]);
        }
        if (endTarget) {
            moved.back() = boundPoint(*endTarget, pts[n - 2], {-1, 0});
        }
    }
    if (moved == pts) {
        return false;
    }
    linear.setPoints(std::move(moved));
    return true;
}

Range rerouteBindings(Layer& layer, const BindingTargets& targets) {
    Range changed;
    for (const ElementPtr& e: layer.getElements()) {
        if (e->getType() != ELEMENT_SHAPE) {
            continue;
        }
        auto* s = static_cast<Shape*>(e.get());
        if (s->isClosed() || (s->getBinding(ShapeEnd::Start).target == 0 && s->getBinding(ShapeEnd::End).target == 0)) {
            continue;
        }
        const Range before(s->getBoundingBox());
        if (reroute(*s, targets)) {
            changed = changed.unite(before).unite(Range(s->getBoundingBox()));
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
