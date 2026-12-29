#include "SelectionPin.h"

#include <algorithm>  // for clamp
#include <cmath>      // for floor, hypot
#include <numbers>    // for pi
#include <utility>    // for pair

#include "util/Util.h"  // for cairo_set_source_rgbi

using xoj::util::Point;

namespace SelectionPin {
namespace {
using P = Point<double>;

double length(const P& v) { return std::hypot(v.x, v.y); }

/// The directions of the upper and the left edge. A line has only one of them, a dot has none
std::pair<P, P> directions(const Corners& c) {
    const P across = c[1] - c[0];
    const P down = c[3] - c[0];
    const double w = length(across);
    const double h = length(down);
    if (w == 0 && h == 0) {
        return {{1, 0}, {0, 1}};
    }
    const P u = w > 0 ? P{across.x / w, across.y / w} : P{down.y / h, -down.x / h};
    const P v = h > 0 ? P{down.x / h, down.y / h} : P{-u.y, u.x};
    return {u, v};
}
}  // namespace

Range Layout::bounds() const {
    // One pixel more for the antialiasing, and one for the upright frame, which is moved to whole pixels
    constexpr double LINE = Metrics::FRAME_STROKE + 2;
    Range r;
    for (const P& p: frame) {
        r.addPoint(p.x - LINE, p.y - LINE);
        r.addPoint(p.x + LINE, p.y + LINE);
    }
    constexpr double DISC = Metrics::RADIUS + 1;
    r.addPoint(pin.x - DISC, pin.y - DISC);
    r.addPoint(pin.x + DISC, pin.y + DISC);
    return r;
}

Layout computeLayout(const Corners& object, double pageWidth, double pageHeight) {
    using namespace Metrics;
    const auto [u, v] = directions(object);
    const P out = u * FRAME_GAP;
    const P up = v * FRAME_GAP;
    Layout l;
    l.frame = {object[0] - out - up, object[1] + out - up, object[2] + out + up, object[3] - out + up};

    const auto& f = l.frame;
    const double width = length(f[1] - f[0]);
    const double height = length(f[3] - f[0]);
    // The pin sits on the upper edge. On a small object it would hide what it marks: there it is above the frame.
    const bool small = width - 2 * FRAME_GAP < MIN_SIDE || height - 2 * FRAME_GAP < MIN_SIDE / 2;
    const double along = small ? width / 2 : INSET;
    const double lift = small ? RADIUS + LIFT_GAP : 0;
    const P above = f[0] + u * along - v * lift;
    const P below = f[3] + u * along + v * lift;
    const auto fits = [&](const P& p) { return p.y >= RADIUS && p.y <= pageHeight - RADIUS; };
    l.pin = fits(above) || !fits(below) ? above : below;

    // Beside the page is little room, or none at the edge of the window
    const P middle{(object[0].x + object[2].x) / 2, (object[0].y + object[2].y) / 2};
    const bool onPage = middle.x >= 0 && middle.x <= pageWidth && middle.y >= 0 && middle.y <= pageHeight;
    if (onPage && pageWidth > 2 * RADIUS && pageHeight > 2 * RADIUS) {
        l.pin = {std::clamp(l.pin.x, RADIUS, pageWidth - RADIUS), std::clamp(l.pin.y, RADIUS, pageHeight - RADIUS)};
    }
    return l;
}

void paint(cairo_t* cr, const Layout& layout, Color accent) {
    using namespace Metrics;
    cairo_save(cr);
    const auto& f = layout.frame;
    const bool upright = f[0].y == f[1].y && f[0].x == f[3].x;
    cairo_new_path(cr);
    for (P p: f) {
        if (upright) {
            p = {std::floor(p.x) + 0.5, std::floor(p.y) + 0.5};
        }
        cairo_line_to(cr, p.x, p.y);
    }
    cairo_close_path(cr);
    cairo_set_dash(cr, nullptr, 0, 0);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
    cairo_set_line_width(cr, FRAME_STROKE);
    Util::cairo_set_source_rgbi(cr, accent);
    cairo_stroke(cr);

    cairo_translate(cr, layout.pin.x, layout.pin.y);
    cairo_arc(cr, 0, 0, RADIUS, 0, 2 * std::numbers::pi);
    cairo_fill(cr);
    // The accent can be any colour of the user's
    constexpr float LIGHT_ACCENT = 0.75F;
    Util::cairo_set_source_rgbi(cr, Util::as_grayscale_color(accent) > LIGHT_ACCENT ? Colors::black : Colors::white);
    // The pin: head, body, collar, needle
    cairo_rectangle(cr, -3, -6, 6, 1.6);
    cairo_move_to(cr, -2, -4.4);
    cairo_line_to(cr, 2, -4.4);
    cairo_line_to(cr, 2, -1);
    cairo_line_to(cr, 4, 1);
    cairo_line_to(cr, 4, 2);
    cairo_line_to(cr, -4, 2);
    cairo_line_to(cr, -4, 1);
    cairo_line_to(cr, -2, -1);
    cairo_close_path(cr);
    cairo_rectangle(cr, -0.6, 2, 1.2, 4.2);
    cairo_fill(cr);
    cairo_restore(cr);
}

}  // namespace SelectionPin
