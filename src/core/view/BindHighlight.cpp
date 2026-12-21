#include "BindHighlight.h"

#include <algorithm>  // for clamp, max
#include <cmath>      // for hypot
#include <cstddef>    // for size_t
#include <numbers>    // for pi
#include <vector>     // for vector

#include "model/Shape.h"         // for Shape
#include "model/ShapeBinding.h"  // for BINDING_GAP
#include "util/Color.h"          // for cairo_set_source_rgbi

namespace xoj::view {

namespace {
constexpr double STROKE_WIDTH_PX = 3.0;
constexpr double DOT_RADIUS_PX = 3.0;  // 6 px diameter
constexpr double OUTLINE_ALPHA = 0.5;

using P = xoj::util::Point<double>;

double signedArea(const std::vector<P>& pts) {
    const std::size_t n = pts.size();
    double area = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const P& a = pts[i];
        const P& b = pts[(i + 1) % n];
        area += a.x * b.y - b.x * a.y;
    }
    return 0.5 * area;
}

/// Offsets a closed outline polygon outward by `gap` along each vertex's miter bisector (clamped so sharp corners
/// don't shoot out). Works for rectangles (sharp or rounded), diamonds, ellipses and arbitrary rotations.
xoj::shape::OutlinePath expandOutline(const xoj::shape::OutlinePath& src, double gap) {
    xoj::shape::OutlinePath out;
    out.closed = true;
    // Skip duplicate consecutive vertices (including last->first) so every edge has a valid unit normal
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
    const std::size_t n = pts.size();
    if (n < 3) {
        return out;
    }
    // In screen coordinates (y down), positive signed area is clockwise, so the outward normal of edge (dx, dy) is
    // (dy, -dx). For negative signed area it is (-dy, dx).
    const double orient = signedArea(pts) >= 0.0 ? 1.0 : -1.0;

    auto edgeNormal = [&](std::size_t i) -> P {
        const P e = pts[(i + 1) % n] - pts[i];
        const double len = std::hypot(e.x, e.y);
        return {orient * e.y / len, -orient * e.x / len};
    };

    out.pts.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const P nPrev = edgeNormal((i + n - 1) % n);
        const P nNext = edgeNormal(i);
        const double bx = nPrev.x + nNext.x;
        const double by = nPrev.y + nNext.y;
        const double blen = std::hypot(bx, by);
        if (blen < 1e-12) {
            out.pts.push_back(pts[i] + nNext * gap);
            continue;
        }
        const P bis{bx / blen, by / blen};
        const double cosHalf = std::clamp(bis.x * nNext.x + bis.y * nNext.y, 0.5, 1.0);
        const double dist = gap / cosHalf;
        out.pts.push_back(pts[i] + bis * dist);
    }
    return out;
}
}  // namespace

BindHighlight BindHighlight::outlineOnly(const Shape& target) {
    BindHighlight h;
    const auto outlinePtr = target.getOutline();
    if (!outlinePtr->empty() && outlinePtr->front().pts.size() >= 3) {
        const double gap = xoj::shape::BINDING_GAP + target.getStyle().width / 2.0;
        h.outline = expandOutline(outlinePtr->front(), gap);
    }
    return h;
}

BindHighlight BindHighlight::fromCandidate(const Shape& target, P landing) {
    BindHighlight h = outlineOnly(target);
    h.landing = landing;
    return h;
}

Range BindHighlight::bounds(double zoom) const {
    const double z = zoom > 0.0 ? zoom : 1.0;
    const double pad = (landing ? std::max(STROKE_WIDTH_PX, DOT_RADIUS_PX * 2.0) : STROKE_WIDTH_PX) / z + 1.0;
    Range rg;
    for (const P& p: outline.pts) {
        rg.addPoint(p.x, p.y);
    }
    if (landing) {
        rg.addPoint(landing->x, landing->y);
    }
    if (rg.isValid()) {
        rg.addPadding(pad);
    }
    return rg;
}

void paintBindHighlight(cairo_t* cr, const BindHighlight& h, double zoom, Color color) {
    const double z = zoom > 0.0 ? zoom : 1.0;
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    if (h.outline.pts.size() >= 3) {
        cairo_new_path(cr);
        cairo_move_to(cr, h.outline.pts[0].x, h.outline.pts[0].y);
        for (std::size_t i = 1; i < h.outline.pts.size(); ++i) {
            cairo_line_to(cr, h.outline.pts[i].x, h.outline.pts[i].y);
        }
        cairo_close_path(cr);
        cairo_set_dash(cr, nullptr, 0, 0);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_set_line_width(cr, STROKE_WIDTH_PX / z);
        Util::cairo_set_source_rgbi(cr, color, OUTLINE_ALPHA);
        cairo_stroke(cr);
    }

    if (h.landing) {
        cairo_new_path(cr);
        cairo_arc(cr, h.landing->x, h.landing->y, DOT_RADIUS_PX / z, 0.0, 2.0 * std::numbers::pi);
        Util::cairo_set_source_rgbi(cr, color, 1.0);
        cairo_fill(cr);
    }

    cairo_restore(cr);
}

}  // namespace xoj::view
