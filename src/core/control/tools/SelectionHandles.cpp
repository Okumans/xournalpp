#include "control/tools/SelectionHandles.h"

#include <algorithm>  // for max, min, minmax
#include <cmath>      // for round
#include <numbers>    // for pi

#include <gdk/gdk.h>  // for GdkRGBA, gdk_cairo_set_source_rgba

#include "control/interaction/ElementInteraction.h"  // for HandleRole

namespace SelectionHandles {

namespace {
/// Visual box centered on (cx, cy), snapped to whole pixels so the strokes stay crisp
Box centered(double cx, double cy, double w, double h) {
    return {std::round(cx - w / 2), std::round(cy - h / 2), w, h};
}

Box square(double cx, double cy, double side) { return {cx - side / 2, cy - side / 2, side, side}; }

Handle makeCorner(CursorSelectionType type, double cx, double cy, double hitSize) {
    Handle h;
    h.type = type;
    h.role = Role::Resize;
    h.shape = Shape::Square;
    h.visual = centered(cx, cy, Metrics::CORNER_SIZE, Metrics::CORNER_SIZE);
    h.hit = square(cx, cy, hitSize + 4);
    return h;
}

Handle makeSide(CursorSelectionType type, bool horizontalEdge, double cx, double cy, double edgeMin, double edgeMax,
                double hitSize) {
    Handle h;
    h.type = type;
    h.role = Role::Resize;
    h.shape = Shape::Pill;
    const double len = Metrics::PILL_LENGTH;
    const double thick = Metrics::PILL_THICKNESS;
    if (horizontalEdge) {
        h.visual = centered(cx, cy, len, thick);
        h.hit = {edgeMin, cy - hitSize / 2, edgeMax - edgeMin, hitSize};
    } else {
        h.visual = centered(cx, cy, thick, len);
        h.hit = {cx - hitSize / 2, edgeMin, hitSize, edgeMax - edgeMin};
    }
    // The pill must leave room for the corner handles on both ends
    const double room = (edgeMax - edgeMin) - len - Metrics::CORNER_SIZE - 2 * Metrics::PILL_GAP;
    h.visible = room >= 0;
    return h;
}

Handle makeCircle(CursorSelectionType type, Role role, double cx, double cy, double diameter, double hit) {
    Handle h;
    h.type = type;
    h.role = role;
    h.shape = Shape::Circle;
    h.visual = centered(cx, cy, diameter, diameter);
    h.hit = square(cx, cy, hit);
    return h;
}

/// Delete: pinned to the top corner at a fixed distance, whatever the button size setting, so it never floats away.
/// Its hit area may overlap the corner's (it has priority) but never the corner handle that is drawn.
Handle makeDelete(double xmin, double xmax, double ymin, double hitSize, double viewWidth) {
    const double actionHit = std::max(hitSize, Metrics::MIN_HIT_SIZE);
    const double deleteDist = Metrics::DELETE_OFFSET;
    const double deleteHit = std::min(actionHit, 2 * (deleteDist - Metrics::CORNER_SIZE / 2 - 2));
    const bool deleteOnRight = xmax + deleteDist + deleteHit / 2 <= viewWidth || xmin - deleteDist - deleteHit / 2 < 0;
    const double deleteX = deleteOnRight ? xmax + deleteDist : xmin - deleteDist;
    return makeCircle(CURSOR_SELECTION_DELETE, Role::Delete, deleteX, ymin - deleteDist, Metrics::DELETE_DIAMETER,
                      deleteHit);
}

void grow(Box& extent, const Box& b) {
    const double x2 = std::max(extent.x + extent.w, b.x + b.w);
    const double y2 = std::max(extent.y + extent.h, b.y + b.h);
    extent.x = std::min(extent.x, b.x);
    extent.y = std::min(extent.y, b.y);
    extent.w = x2 - extent.x;
    extent.h = y2 - extent.y;
}
/// Everything drawn or grabbable, plus `margin` on every side
Box extentOf(const Box& box, const std::vector<Handle>& handles, double margin) {
    Box extent = box;
    for (const Handle& h: handles) {
        grow(extent, h.visual);
        grow(extent, h.hit);
    }
    extent.x -= margin;
    extent.y -= margin;
    extent.w += 2 * margin;
    extent.h += 2 * margin;
    return extent;
}
}  // namespace

const Handle* Layout::find(CursorSelectionType type) const {
    auto it = std::find_if(handles.begin(), handles.end(), [type](const Handle& h) { return h.type == type; });
    return it == handles.end() ? nullptr : &*it;
}

CursorSelectionType Layout::hitTest(double x, double y) const {
    for (const Handle& h: handles) {
        if (h.hit.contains(x, y)) {
            return h.type;
        }
    }
    return CURSOR_SELECTION_NONE;
}

Layout computeLayout(double x1, double y1, double x2, double y2, double hitSize, double viewWidth) {
    const auto [xmin, xmax] = std::minmax(x1, x2);
    const auto [ymin, ymax] = std::minmax(y1, y2);
    const double cx = (x1 + x2) / 2;
    const double cy = (y1 + y2) / 2;

    Layout l;
    l.box = {xmin, ymin, xmax - xmin, ymax - ymin};

    // Rotate and delete: big enough to hit, and far enough away not to touch the resize hit areas (at any hitSize)
    const double actionHit = std::max(hitSize, Metrics::MIN_HIT_SIZE);
    const double cornerHalfHit = (hitSize + 4) / 2;

    // Order = hit priority: the actions, then corners, then the long side areas
    const double rotateDist =
            std::max(Metrics::ROTATE_STEM + Metrics::ROTATE_DIAMETER / 2, cornerHalfHit + actionHit / 2 + 1);
    l.handles.push_back(makeCircle(CURSOR_SELECTION_ROTATE, Role::Rotate, cx, ymin - rotateDist,
                                   Metrics::ROTATE_DIAMETER, actionHit));
    l.stemX = std::round(cx) + 0.5;  // odd stroke width: sit on a pixel center
    l.stemFromY = ymin;
    l.stemToY = ymin - rotateDist + Metrics::ROTATE_DIAMETER / 2;

    l.handles.push_back(makeDelete(xmin, xmax, ymin, hitSize, viewWidth));

    l.handles.push_back(makeCorner(CURSOR_SELECTION_TOP_LEFT, x1, y1, hitSize));
    l.handles.push_back(makeCorner(CURSOR_SELECTION_TOP_RIGHT, x2, y1, hitSize));
    l.handles.push_back(makeCorner(CURSOR_SELECTION_BOTTOM_LEFT, x1, y2, hitSize));
    l.handles.push_back(makeCorner(CURSOR_SELECTION_BOTTOM_RIGHT, x2, y2, hitSize));

    l.handles.push_back(makeSide(CURSOR_SELECTION_TOP, true, cx, y1, xmin, xmax, hitSize));
    l.handles.push_back(makeSide(CURSOR_SELECTION_BOTTOM, true, cx, y2, xmin, xmax, hitSize));
    l.handles.push_back(makeSide(CURSOR_SELECTION_LEFT, false, x1, cy, ymin, ymax, hitSize));
    l.handles.push_back(makeSide(CURSOR_SELECTION_RIGHT, false, x2, cy, ymin, ymax, hitSize));

    l.extent = extentOf(l.box, l.handles, Metrics::PAINT_MARGIN);
    return l;
}

Layout computeHandlesLayout(double x1, double y1, double x2, double y2, double hitSize, double viewWidth) {
    const auto [xmin, xmax] = std::minmax(x1, x2);
    const auto [ymin, ymax] = std::minmax(y1, y2);

    Layout l;
    l.box = {xmin, ymin, xmax - xmin, ymax - ymin};
    l.handles.push_back(makeDelete(xmin, xmax, ymin, hitSize, viewWidth));
    // The element handles lie inside the box (they are points of the element); their dots stick out by a radius
    const double dotRadius = std::max(Metrics::ENDPOINT_DIAMETER, Metrics::MIDPOINT_DIAMETER) / 2;
    l.extent = extentOf(l.box, l.handles, Metrics::PAINT_MARGIN + dotRadius + Metrics::HANDLE_STROKE);
    return l;
}

double handleDotDiameter(xoj::interaction::HandleRole role) {
    using xoj::interaction::HandleRole;
    switch (role) {
        case HandleRole::Endpoint:
        case HandleRole::Point:
            return Metrics::ENDPOINT_DIAMETER;
        case HandleRole::Midpoint:
            return Metrics::MIDPOINT_DIAMETER;
    }
    return Metrics::ENDPOINT_DIAMETER;
}

void paintHandleDot(cairo_t* cr, double cx, double cy, xoj::interaction::HandleRole role, bool hovered,
                    const GdkRGBA& accent) {
    // A solid white face on any page, so the dot reads as a grabbable control on dark and light pages alike
    const GdkRGBA face = {1, 1, 1, 1};
    const double r = (handleDotDiameter(role) - Metrics::HANDLE_STROKE) / 2;
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * std::numbers::pi);
    gdk_cairo_set_source_rgba(cr, hovered ? &accent : &face);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, Metrics::HANDLE_STROKE);
    gdk_cairo_set_source_rgba(cr, &accent);
    cairo_stroke(cr);
}

}  // namespace SelectionHandles
