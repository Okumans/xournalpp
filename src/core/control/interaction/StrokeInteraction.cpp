#include "StrokeInteraction.h"

#include <algorithm>  // for max, minmax
#include <utility>    // for move

#include "model/Point.h"    // for Point
#include "model/Stroke.h"   // for Stroke
#include "view/LinkLook.h"  // for OutlineLook

namespace xoj::interaction {

std::unique_ptr<xoj::view::LinkLook> StrokeInteraction::linkLook(const Element& e) const {
    const auto& stroke = static_cast<const Stroke&>(e);
    const auto& points = stroke.getPointVector();
    if (points.empty()) {
        return nullptr;
    }
    xoj::view::OutlineLook::Path path;
    path.points.reserve(points.size());
    double width = stroke.hasPressure() ? 0.0 : stroke.getWidth();
    for (const auto& p: points) {
        path.points.emplace_back(p.x, p.y);
        width = std::max(width, p.z);  // The width of the segment with a pressure, Point::NO_PRESSURE (< 0) without
    }
    return std::make_unique<xoj::view::OutlineLook>(std::vector{std::move(path)}, width);
}

std::optional<Underline> StrokeInteraction::underline(const Element& e) const {
    const auto& stroke = static_cast<const Stroke&>(e);
    const auto& points = stroke.getPointVector();
    if (stroke.getToolType() != StrokeTool::HIGHLIGHTER || points.size() != 2 || points[0].y != points[1].y) {
        return std::nullopt;
    }
    const auto [left, right] = std::minmax(points[0].x, points[1].x);
    return Underline{left, right, points[0].y};
}

bool StrokeInteraction::eraserTouches(const Element& e, double x, double y, double halfSize) const {
    return static_cast<const Stroke&>(e).intersects(x, y, halfSize);
}

}  // namespace xoj::interaction
