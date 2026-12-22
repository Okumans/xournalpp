#include "HoverHighlight.h"

#include <algorithm>  // for max
#include <cstddef>    // for size_t
#include <numbers>    // for pi
#include <utility>    // for move

#include "util/Color.h"  // for cairo_set_source_rgbi

namespace xoj::view {

namespace {
constexpr double BOX_LINE_WIDTH_PX = 1.0;
constexpr double BOX_DASH_PX = 3.0;
constexpr double BOX_OUTSET_PX = 1.0;
constexpr double BOX_DIRTY_PAD_PX = 3.0;

constexpr double LINEAR_HALO_EXTRA_PX = 6.0;
constexpr double LINEAR_HALO_ALPHA = 0.35;
constexpr double ENDPOINT_RING_RADIUS_PX = 4.0;
constexpr double ENDPOINT_RING_WIDTH_PX = 1.5;
constexpr double ENDPOINT_RING_ALPHA = 0.6;

constexpr double CLOSED_OUTLINE_WIDTH_PX = 2.0;
constexpr double CLOSED_OUTLINE_ALPHA = 0.65;

inline double safeZoom(double zoom) { return zoom > 0.0 ? zoom : 1.0; }

void paintRing(cairo_t* cr, const xoj::util::Point<double>& p, double radius, double lineWidth, Color color,
               double alpha) {
    cairo_new_path(cr);
    cairo_arc(cr, p.x, p.y, radius, 0.0, 2.0 * std::numbers::pi);
    cairo_set_line_width(cr, lineWidth);
    Util::cairo_set_source_rgbi(cr, color, alpha);
    cairo_stroke(cr);
}
}  // namespace

BoxHoverHighlight::BoxHoverHighlight(xoj::util::Rectangle<double> box): box(box) {}

Range BoxHoverHighlight::bounds(double zoom) const {
    Range rg(box);
    rg.addPadding(BOX_DIRTY_PAD_PX / safeZoom(zoom));
    return rg;
}

void BoxHoverHighlight::paint(cairo_t* cr, double zoom, Color color) const {
    const double z = safeZoom(zoom);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    Util::cairo_set_source_rgbi(cr, color, 1.0);
    cairo_set_line_width(cr, BOX_LINE_WIDTH_PX / z);
    const double dash[] = {BOX_DASH_PX / z, BOX_DASH_PX / z};
    cairo_set_dash(cr, dash, 2, 0.0);
    cairo_rectangle(cr, box.x - BOX_OUTSET_PX / z, box.y - BOX_OUTSET_PX / z, box.width + 2.0 * BOX_OUTSET_PX / z,
                    box.height + 2.0 * BOX_OUTSET_PX / z);
    cairo_stroke(cr);
    cairo_restore(cr);
}

bool BoxHoverHighlight::equals(const HoverHighlight& other) const {
    const auto* o = dynamic_cast<const BoxHoverHighlight*>(&other);
    return o != nullptr && box == o->box;
}

LinearShapeHoverHighlight::LinearShapeHoverHighlight(std::vector<xoj::util::Point<double>> shaft,
                                                     xoj::util::Point<double> start, xoj::util::Point<double> end,
                                                     double strokeWidth):
        shaft(std::move(shaft)), start(start), end(end), strokeWidth(strokeWidth) {}

Range LinearShapeHoverHighlight::bounds(double zoom) const {
    const double z = safeZoom(zoom);
    Range rg;
    for (const auto& p: shaft) {
        rg.addPoint(p.x, p.y);
    }
    rg.addPoint(start.x, start.y);
    rg.addPoint(end.x, end.y);
    if (rg.isValid()) {
        const double haloHalf = 0.5 * (strokeWidth + LINEAR_HALO_EXTRA_PX / z);
        const double ringExtent = (ENDPOINT_RING_RADIUS_PX + 0.5 * ENDPOINT_RING_WIDTH_PX) / z;
        rg.addPadding(std::max(haloHalf, ringExtent) + 1.0 / z);
    }
    return rg;
}

void LinearShapeHoverHighlight::paint(cairo_t* cr, double zoom, Color color) const {
    const double z = safeZoom(zoom);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_set_dash(cr, nullptr, 0, 0.0);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);

    if (shaft.size() >= 2) {
        cairo_new_path(cr);
        cairo_move_to(cr, shaft[0].x, shaft[0].y);
        for (std::size_t i = 1; i < shaft.size(); ++i) {
            cairo_line_to(cr, shaft[i].x, shaft[i].y);
        }
        cairo_set_line_width(cr, strokeWidth + LINEAR_HALO_EXTRA_PX / z);
        Util::cairo_set_source_rgbi(cr, color, LINEAR_HALO_ALPHA);
        cairo_stroke(cr);
    }

    const double ringRadius = ENDPOINT_RING_RADIUS_PX / z;
    const double ringWidth = ENDPOINT_RING_WIDTH_PX / z;
    paintRing(cr, start, ringRadius, ringWidth, color, ENDPOINT_RING_ALPHA);
    if (end != start) {
        paintRing(cr, end, ringRadius, ringWidth, color, ENDPOINT_RING_ALPHA);
    }

    cairo_restore(cr);
}

bool LinearShapeHoverHighlight::equals(const HoverHighlight& other) const {
    const auto* o = dynamic_cast<const LinearShapeHoverHighlight*>(&other);
    return o != nullptr && strokeWidth == o->strokeWidth && start == o->start && end == o->end && shaft == o->shaft;
}

ClosedShapeHoverHighlight::ClosedShapeHoverHighlight(xoj::shape::OutlinePath outline): outline(std::move(outline)) {}

Range ClosedShapeHoverHighlight::bounds(double zoom) const {
    const double z = safeZoom(zoom);
    Range rg;
    for (const auto& p: outline.pts) {
        rg.addPoint(p.x, p.y);
    }
    if (rg.isValid()) {
        rg.addPadding(0.5 * CLOSED_OUTLINE_WIDTH_PX / z + 1.0 / z);
    }
    return rg;
}

void ClosedShapeHoverHighlight::paint(cairo_t* cr, double zoom, Color color) const {
    if (outline.pts.size() < 3) {
        return;
    }
    const double z = safeZoom(zoom);
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_new_path(cr);
    cairo_move_to(cr, outline.pts[0].x, outline.pts[0].y);
    for (std::size_t i = 1; i < outline.pts.size(); ++i) {
        cairo_line_to(cr, outline.pts[i].x, outline.pts[i].y);
    }
    cairo_close_path(cr);
    cairo_set_dash(cr, nullptr, 0, 0.0);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, CLOSED_OUTLINE_WIDTH_PX / z);
    Util::cairo_set_source_rgbi(cr, color, CLOSED_OUTLINE_ALPHA);
    cairo_stroke(cr);
    cairo_restore(cr);
}

bool ClosedShapeHoverHighlight::equals(const HoverHighlight& other) const {
    const auto* o = dynamic_cast<const ClosedShapeHoverHighlight*>(&other);
    return o != nullptr && outline.closed == o->outline.closed && outline.pts == o->outline.pts;
}

}  // namespace xoj::view
