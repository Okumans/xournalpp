#include "ShapeFlatten.h"

#include <algorithm>  // for min
#include <cmath>      // for lround
#include <memory>     // for make_unique
#include <utility>    // for move

#include "util/Color.h"   // for Color
#include "util/Matrix.h"  // for Matrix
#include "util/Point.h"   // for Point

#include "Point.h"       // for Point
#include "Shape.h"       // for Shape
#include "ShapeTypes.h"  // for ShapeStyle
#include "Stroke.h"      // for Stroke, StrokeTool
#include "Text.h"        // for Text

namespace xoj::shape {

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

    bool isBody = true;
    for (const auto& path: *outline) {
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

    if (const Text* label = shape.getLabel(); label && !label->getText().empty()) {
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
