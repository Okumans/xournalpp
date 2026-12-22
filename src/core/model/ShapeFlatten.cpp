#include "ShapeFlatten.h"

#include <algorithm>  // for max, min
#include <array>      // for array
#include <cmath>      // for hypot, lround
#include <memory>     // for make_unique
#include <utility>    // for move
#include <vector>     // for vector

#include "util/Color.h"      // for Color
#include "util/Matrix.h"     // for Matrix
#include "util/Point.h"      // for Point
#include "util/Rectangle.h"  // for Rectangle

#include "Point.h"             // for Point
#include "Shape.h"             // for Shape
#include "ShapeLabelLayout.h"  // for LINEAR_LABEL_GAP
#include "ShapeTypes.h"        // for ShapeStyle
#include "Stroke.h"            // for Stroke, StrokeTool
#include "Text.h"              // for Text

namespace xoj::shape {

namespace {
constexpr double kClipEps = 1e-9;

using Segment = std::pair<P, P>;

bool samePoint(P a, P b) { return std::hypot(a.x - b.x, a.y - b.y) <= kClipEps; }

/// Clips segment (a, b) against the exterior of the strict interior of `hole` using Liang-Barsky.
/// Returns 0, 1, or 2 non-degenerate exterior sub-segments.
auto clipSegmentOutsideRect(P a, P b, const xoj::util::Rectangle<double>& hole) -> std::vector<Segment> {
    std::vector<Segment> out;
    if (samePoint(a, b)) {
        return out;
    }
    if (hole.width <= 0.0 || hole.height <= 0.0) {
        out.emplace_back(a, b);
        return out;
    }

    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const std::array<double, 4> p = {-dx, dx, -dy, dy};
    const std::array<double, 4> q = {a.x - hole.x, hole.x + hole.width - a.x, a.y - hole.y, hole.y + hole.height - a.y};

    double tEnter = 0.0;
    double tExit = 1.0;
    for (size_t i = 0; i < 4; ++i) {
        if (p[i] == 0.0) {
            // Parallel to boundary: if on or outside the half-space boundary, it never enters the strict interior
            if (q[i] <= 0.0) {
                out.emplace_back(a, b);
                return out;
            }
        } else {
            const double t = q[i] / p[i];
            if (p[i] < 0.0) {
                tEnter = std::max(tEnter, t);
            } else {
                tExit = std::min(tExit, t);
            }
        }
    }

    // No intersection with the strict interior (outside or merely tangent / touching a corner)
    if (tEnter >= tExit) {
        out.emplace_back(a, b);
        return out;
    }

    const auto at = [&](double t) { return P{a.x + t * dx, a.y + t * dy}; };
    if (tEnter > 0.0) {
        const P end = at(tEnter);
        if (!samePoint(a, end)) {
            out.emplace_back(a, end);
        }
    }
    if (tExit < 1.0) {
        const P start = at(tExit);
        if (!samePoint(start, b)) {
            out.emplace_back(start, b);
        }
    }
    return out;
}

/// Clips an open polyline against the exterior of `hole`, stitching contiguous sub-segments into open paths.
auto clipPolylineOutsideRect(const OutlinePath& body, const xoj::util::Rectangle<double>& hole)
        -> std::vector<OutlinePath> {
    std::vector<OutlinePath> paths;
    OutlinePath current;
    const auto flush = [&]() {
        if (current.pts.size() >= 2) {
            paths.push_back(std::move(current));
        }
        current = {};
    };

    for (size_t i = 1; i < body.pts.size(); ++i) {
        for (const auto& [s0, s1]: clipSegmentOutsideRect(body.pts[i - 1], body.pts[i], hole)) {
            if (current.pts.empty()) {
                current.pts.push_back(s0);
                current.pts.push_back(s1);
            } else if (samePoint(current.pts.back(), s0)) {
                current.pts.push_back(s1);
            } else {
                flush();
                current.pts.push_back(s0);
                current.pts.push_back(s1);
            }
        }
    }
    flush();
    return paths;
}
}  // namespace

static auto toStrokePoints(const OutlinePath& path) -> std::vector<Point> {
    std::vector<Point> pts;
    pts.reserve(path.pts.size() + 1);
    for (const auto& p: path.pts) {
        pts.emplace_back(p.x, p.y);
    }
    if (path.closed && !pts.empty() && (pts.front().x != pts.back().x || pts.front().y != pts.back().y)) {
        pts.push_back(pts.front());
    }
    return pts;
}

auto flattenToElements(const Shape& shape) -> std::vector<ElementPtr> {
    std::vector<ElementPtr> result;
    const ShapeStyle& style = shape.getStyle();
    const auto outline = shape.getOutline();

    auto addStroke = [&](const OutlinePath& path, Color color, double width, int fill) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(StrokeTool::PEN);
        s->setColor(color);
        s->setWidth(width);
        s->setFill(fill);
        s->setPointVector(toStrokePoints(path));
        return s;
    };

    const Text* label = shape.getLabel();
    const bool hasLabel = label && !label->getText().empty();
    xoj::util::Rectangle<double> labelHole;
    const bool clipLinearBody = !shape.isClosed() && hasLabel;
    if (clipLinearBody) {
        const auto& box = label->getBoundingBox();
        labelHole = xoj::util::Rectangle<double>(box.x - LINEAR_LABEL_GAP, box.y - LINEAR_LABEL_GAP,
                                                 box.width + 2 * LINEAR_LABEL_GAP, box.height + 2 * LINEAR_LABEL_GAP);
    }

    bool isBody = true;
    for (const auto& path: *outline) {
        if (clipLinearBody && isBody) {
            for (const auto& clipped: clipPolylineOutsideRect(path, labelHole)) {
                auto s = addStroke(clipped, shape.getColor(), style.width, -1);
                s->setLineStyle(style.lineStyle);
                result.push_back(std::move(s));
            }
            isBody = false;
            continue;
        }
        if (path.closed && path.fillable && style.fill && shape.isClosed() && result.empty()) {
            Color fillColor = *style.fill;
            // Strokes have no opacity of their own: fold it into the fill alpha (the outline keeps its colour)
            const int fillAlpha = static_cast<int>(std::lround(fillColor.alpha * style.opacity));
            fillColor.alpha = 0xff;
            result.push_back(addStroke(path, fillColor, std::min(style.width, 0.5), fillAlpha));
        }
        // Fillable head paths (closed arrow heads) are painted solid
        const bool solidHead = !shape.isClosed() && path.fillable;
        auto s = addStroke(path, shape.getColor(), style.width, solidHead ? 255 : -1);
        // As on the canvas, the line style only applies to the body: the heads of a linear shape (all paths after
        // the first) are solid
        if (shape.isClosed() || isBody) {
            s->setLineStyle(style.lineStyle);
        }
        isBody = false;
        result.push_back(std::move(s));
    }

    if (!result.empty()) {
        auto* first = dynamic_cast<Stroke*>(result.front().get());
        first->setTimestamp(shape.getTimestamp());
        first->setAudioFilename(shape.getAudioFilename());
    }

    if (hasLabel) {
        // The old format has no rotated text: the text box is axis-aligned, centred on the centre of the label box
        auto text = label->cloneText();
        const auto box = shape.getLabelBox();
        const double textHeight = label->getNaturalSize().height;
        text->setWrap(box.wrapWidth);
        text->setTransformation(
                xoj::util::Matrix::TRANSLATION(box.centre.x - box.wrapWidth / 2.0, box.centre.y - textHeight / 2.0));
        result.push_back(std::move(text));
    }
    return result;
}

}  // namespace xoj::shape
