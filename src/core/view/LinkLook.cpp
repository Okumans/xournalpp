#include "LinkLook.h"

#include <algorithm>  // for min
#include <array>      // for array
#include <cmath>      // for hypot
#include <numbers>    // for pi
#include <utility>    // for move

#include "control/settings/CanvasColors.h"  // for CanvasRole, fillAlpha
#include "util/raii/CairoWrappers.h"        // for CairoSaveGuard

namespace xoj::view {

namespace {
constexpr double TINT_PAD_PX = 2.0;
constexpr double TINT_RADIUS_PX = 3.0;
constexpr double UNDERLINE_WIDTH_PX = 1.5;
constexpr double UNDERLINE_ALPHA = 0.85;
constexpr double REST_UNDERLINE_WIDTH_PX = 1.0;
constexpr double REST_UNDERLINE_ALPHA = 0.7;

/// How far a halo reaches out of the line it follows
constexpr double HALO_PX = 3.0;
constexpr double HALO_ALPHA = 0.55;
constexpr double REST_HALO_PX = 2.0;
constexpr double REST_HALO_ALPHA = 0.35;

double safeZoom(double zoom) { return zoom > 0.0 ? zoom : 1.0; }

xoj::util::Point<double> unit(double x, double y, xoj::util::Point<double> fallback) {
    const double length = std::hypot(x, y);
    return length > 0.0 ? xoj::util::Point<double>(x / length, y / length) : fallback;
}

void roundedRectangle(cairo_t* cr, double x, double y, double w, double h, double radius) {
    constexpr double PI = std::numbers::pi;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - radius, y + radius, radius, -PI / 2, 0);
    cairo_arc(cr, x + w - radius, y + h - radius, radius, 0, PI / 2);
    cairo_arc(cr, x + radius, y + h - radius, radius, PI / 2, PI);
    cairo_arc(cr, x + radius, y + radius, radius, PI, 3 * PI / 2);
    cairo_close_path(cr);
}
}  // namespace

bool UnderlineLook::Line::contains(const xoj::util::Point<double>& p) const {
    const double dx = p.x - origin.x;
    const double dy = p.y - origin.y;
    // A text box can be sheared: the axes are not always perpendicular
    const double det = along.x * down.y - along.y * down.x;
    if (det == 0.0) {
        return false;
    }
    const double x = (dx * down.y - dy * down.x) / det;
    const double y = (along.x * dy - along.y * dx) / det;
    return 0.0 <= x && x <= width && 0.0 <= y && y <= height;
}

UnderlineLook::UnderlineLook(std::vector<Line> lines, bool rests): lines(std::move(lines)), rests(rests) {}

auto UnderlineLook::line(const xoj::util::Matrix& matrix, const xoj::util::Rectangle<double>& rect) -> Line {
    return {matrix * xoj::util::Point<double>(rect.x, rect.y), unit(matrix.xx, matrix.yx, {1.0, 0.0}),
            unit(matrix.xy, matrix.yy, {0.0, 1.0}), rect.width * std::hypot(matrix.xx, matrix.yx),
            rect.height * std::hypot(matrix.xy, matrix.yy)};
}

auto UnderlineLook::line(const xoj::util::Rectangle<double>& rect) -> Line {
    return {{rect.x, rect.y}, {1.0, 0.0}, {0.0, 1.0}, rect.width, rect.height};
}

auto UnderlineLook::linesOf(const xoj::util::Matrix& matrix, PangoLayout* layout) -> std::vector<Line> {
    std::vector<Line> lines;
    PangoLayoutIter* iter = pango_layout_get_iter(layout);
    do {
        PangoRectangle logical{};
        pango_layout_iter_get_line_extents(iter, nullptr, &logical);
        if (logical.width > 0) {  // not for an empty line
            constexpr double SCALE = PANGO_SCALE;
            lines.push_back(line(matrix, xoj::util::Rectangle<double>(logical.x / SCALE, logical.y / SCALE,
                                                                      logical.width / SCALE, logical.height / SCALE)));
        }
    } while (pango_layout_iter_next_line(iter));
    pango_layout_iter_free(iter);
    return lines;
}

Range UnderlineLook::bounds(double zoom) const {
    Range range;
    for (const auto& l: lines) {
        for (const double w: {0.0, l.width}) {
            for (const double h: {0.0, l.height}) {
                range.addPoint(l.origin.x + w * l.along.x + h * l.down.x, l.origin.y + w * l.along.y + h * l.down.y);
            }
        }
    }
    if (range.isValid()) {
        range.addPadding(MAX_EXTENT_PX / safeZoom(zoom));
    }
    return range;
}

void UnderlineLook::paint(cairo_t* cr, double zoom, Color color, LinkState state) const {
    const double px = 1.0 / safeZoom(zoom);
    if (state == LinkState::Rest && !rests) {
        return;
    }
    xoj::util::CairoSaveGuard guard(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_dash(cr, nullptr, 0, 0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    for (const auto& l: lines) {
        xoj::util::CairoSaveGuard lineGuard(cr);
        cairo_matrix_t frame;
        cairo_matrix_init(&frame, l.along.x, l.along.y, l.down.x, l.down.y, l.origin.x, l.origin.y);
        cairo_transform(cr, &frame);
        if (cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
            return;
        }
        if (state == LinkState::Rest) {
            Util::cairo_set_source_rgbi(cr, color, REST_UNDERLINE_ALPHA);
            cairo_set_line_width(cr, REST_UNDERLINE_WIDTH_PX * px);
            cairo_move_to(cr, 0.0, l.height + 0.5 * REST_UNDERLINE_WIDTH_PX * px);
            cairo_line_to(cr, l.width, l.height + 0.5 * REST_UNDERLINE_WIDTH_PX * px);
            cairo_stroke(cr);
            continue;
        }
        const double pad = TINT_PAD_PX * px;
        const double w = l.width + 2 * pad;
        const double h = l.height + 2 * pad;
        const double radius = std::min({TINT_RADIUS_PX * px, w / 2, h / 2});
        roundedRectangle(cr, -pad, -pad, w, h, radius);
        Util::cairo_set_source_rgbi(cr, color, CanvasColors::fillAlpha(CanvasRole::LinkHighlight));
        cairo_fill(cr);
        Util::cairo_set_source_rgbi(cr, color, UNDERLINE_ALPHA);
        cairo_set_line_width(cr, UNDERLINE_WIDTH_PX * px);
        const double y = h - pad - 0.5 * UNDERLINE_WIDTH_PX * px;
        cairo_move_to(cr, radius - pad, y);
        cairo_line_to(cr, w - pad - radius, y);
        cairo_stroke(cr);
    }
}

bool UnderlineLook::restsBehind() const { return false; }

bool UnderlineLook::equals(const LinkLook& other) const {
    const auto* o = dynamic_cast<const UnderlineLook*>(&other);
    return o && lines == o->lines && rests == o->rests;
}

OutlineLook::OutlineLook(std::vector<Path> paths, double lineWidth): paths(std::move(paths)), lineWidth(lineWidth) {}

auto OutlineLook::border(const xoj::util::Matrix& matrix, const xoj::util::Rectangle<double>& rect) -> Path {
    const double right = rect.x + rect.width;
    const double bottom = rect.y + rect.height;
    return {{matrix * xoj::util::Point<double>(rect.x, rect.y), matrix * xoj::util::Point<double>(right, rect.y),
             matrix * xoj::util::Point<double>(right, bottom), matrix * xoj::util::Point<double>(rect.x, bottom)},
            true};
}

Range OutlineLook::bounds(double zoom) const {
    Range range;
    for (const auto& path: paths) {
        for (const auto& p: path.points) {
            range.addPoint(p.x, p.y);
        }
    }
    if (range.isValid()) {
        range.addPadding(0.5 * lineWidth + MAX_EXTENT_PX / safeZoom(zoom));
    }
    return range;
}

void OutlineLook::paint(cairo_t* cr, double zoom, Color color, LinkState state) const {
    const bool rest = state == LinkState::Rest;
    xoj::util::CairoSaveGuard guard(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_dash(cr, nullptr, 0, 0);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_new_path(cr);
    for (const auto& path: paths) {
        cairo_new_sub_path(cr);
        for (const auto& p: path.points) {
            cairo_line_to(cr, p.x, p.y);
        }
        if (path.closed) {
            cairo_close_path(cr);
        }
    }
    // One stroke for all paths: where they meet, the halo is not darker
    cairo_set_line_width(cr, lineWidth + 2.0 * (rest ? REST_HALO_PX : HALO_PX) / safeZoom(zoom));
    Util::cairo_set_source_rgbi(cr, color, rest ? REST_HALO_ALPHA : HALO_ALPHA);
    cairo_stroke(cr);
}

bool OutlineLook::restsBehind() const { return true; }

bool OutlineLook::equals(const LinkLook& other) const {
    const auto* o = dynamic_cast<const OutlineLook*>(&other);
    return o && lineWidth == o->lineWidth && paths == o->paths;
}

}  // namespace xoj::view
