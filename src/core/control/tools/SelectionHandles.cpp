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

Layout computeLayout(double x1, double y1, double x2, double y2, double hitSize) {
    const auto [xmin, xmax] = std::minmax(x1, x2);
    const auto [ymin, ymax] = std::minmax(y1, y2);
    const double cx = (x1 + x2) / 2;
    const double cy = (y1 + y2) / 2;

    Layout l;
    l.box = {xmin, ymin, xmax - xmin, ymax - ymin};

    // Rotate: big enough to hit, and far enough away not to touch the resize hit areas (at any hitSize)
    const double actionHit = std::max(hitSize, Metrics::MIN_HIT_SIZE);
    const double cornerHalfHit = (hitSize + 4) / 2;

    // Order = hit priority: the rotate handle, then corners, then the long side areas
    const double rotateDist =
            std::max(Metrics::ROTATE_STEM + Metrics::ROTATE_DIAMETER / 2, cornerHalfHit + actionHit / 2 + 1);
    l.handles.push_back(makeCircle(CURSOR_SELECTION_ROTATE, Role::Rotate, cx, ymin - rotateDist,
                                   Metrics::ROTATE_DIAMETER, actionHit));
    l.stemX = std::round(cx) + 0.5;  // odd stroke width: sit on a pixel center
    l.stemFromY = ymin;
    l.stemToY = ymin - rotateDist + Metrics::ROTATE_DIAMETER / 2;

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

Layout computeHandlesLayout(double x1, double y1, double x2, double y2) {
    const auto [xmin, xmax] = std::minmax(x1, x2);
    const auto [ymin, ymax] = std::minmax(y1, y2);

    Layout l;
    l.box = {xmin, ymin, xmax - xmin, ymax - ymin};
    // The element handles lie inside the box (they are points of the element); their dots stick out by a radius, and
    // the halo of the dragged one by more
    const double dotRadius = std::max(Metrics::DRAG_HALO_DIAMETER, Metrics::ENDPOINT_DRAG_DIAMETER) / 2;
    l.extent = extentOf(l.box, l.handles, Metrics::PAINT_MARGIN + dotRadius + Metrics::DOT_RING);
    return l;
}

double handleDotDiameter(xoj::interaction::HandleRole role, DotState state) {
    using xoj::interaction::HandleRole;
    switch (role) {
        case HandleRole::Endpoint:
        case HandleRole::Point:
            switch (state) {
                case DotState::Normal:
                    return Metrics::ENDPOINT_DIAMETER;
                case DotState::Hovered:
                    return Metrics::ENDPOINT_HOVER_DIAMETER;
                case DotState::Dragged:
                    return Metrics::ENDPOINT_DRAG_DIAMETER;
            }
            break;
        case HandleRole::Midpoint:
            return state == DotState::Normal ? Metrics::MIDPOINT_DIAMETER : Metrics::MIDPOINT_HOVER_DIAMETER;
    }
    return Metrics::ENDPOINT_DIAMETER;
}

void paintHandleDot(cairo_t* cr, double cx, double cy, xoj::interaction::HandleRole role, DotState state,
                    const GdkRGBA& accent) {
    if (role == xoj::interaction::HandleRole::Midpoint) {
        // Lighter "insert here" handle: soft translucent white face with a thinner muted ring, muted accent on hover
        const bool hovered = state != DotState::Normal;
        const double ring = Metrics::MIDPOINT_RING;
        const double r = (handleDotDiameter(role, state) - ring) / 2;
        const GdkRGBA face = hovered ? GdkRGBA{accent.red, accent.green, accent.blue,
                                               static_cast<float>(Metrics::MIDPOINT_HOVER_ALPHA)} :
                                       GdkRGBA{1, 1, 1, static_cast<float>(Metrics::MIDPOINT_FACE_ALPHA)};
        const GdkRGBA stroke = hovered ? accent :
                                         GdkRGBA{accent.red, accent.green, accent.blue,
                                                 static_cast<float>(Metrics::MIDPOINT_RING_ALPHA)};
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, cy, r, 0, 2 * std::numbers::pi);
        gdk_cairo_set_source_rgba(cr, &face);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, ring);
        gdk_cairo_set_source_rgba(cr, &stroke);
        cairo_stroke(cr);
        return;
    }
    if (state == DotState::Dragged) {
        // The pointer sits on the dot: a halo wider than it keeps the dot in sight
        const GdkRGBA halo = {accent.red, accent.green, accent.blue, static_cast<float>(Metrics::DRAG_HALO_ALPHA)};
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, cy, Metrics::DRAG_HALO_DIAMETER / 2, 0, 2 * std::numbers::pi);
        gdk_cairo_set_source_rgba(cr, &halo);
        cairo_fill(cr);
    }
    // A solid white face on any page, so the dot reads as a grabbable control on dark and light pages alike
    const GdkRGBA face = {1, 1, 1, 1};
    const double r = (handleDotDiameter(role, state) - Metrics::DOT_RING) / 2;
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * std::numbers::pi);
    gdk_cairo_set_source_rgba(cr, state == DotState::Normal ? &face : &accent);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, Metrics::DOT_RING);
    gdk_cairo_set_source_rgba(cr, &accent);
    cairo_stroke(cr);
}

}  // namespace SelectionHandles
