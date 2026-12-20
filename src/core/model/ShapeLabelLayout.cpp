#include "ShapeLabelLayout.h"

#include <cmath>    // for sqrt, hypot
#include <cstddef>  // for size_t
#include <numbers>  // for sqrt2
#include <vector>   // for vector

#include "model/Text.h"   // for Text
#include "util/Assert.h"  // for xoj_assert

namespace xoj::shape {
constexpr double SQRT2 = std::numbers::sqrt2;

auto closedLabelBox(ShapeKind kind, const Frame& frame) -> LabelBox {
    xoj_assert(isClosedKind(kind));
    double width;
    switch (kind) {
        case ShapeKind::Diamond:
            width = frame.width / 2.0;
            break;
        case ShapeKind::Ellipse:
            width = frame.width / SQRT2;
            break;
        default:
            width = frame.width - 2.0 * LABEL_PADDING;
            break;
    }
    // `!(width >= 1)` also catches NaN, which std::max would let through to Pango
    if (!(width >= 1.0)) {
        width = 1.0;
    }
    return {frame.centre, width, frame.angle};
}

double innerHeight(ShapeKind kind, double frameHeight) {
    switch (kind) {
        case ShapeKind::Diamond:
            return frameHeight / 2.0;
        case ShapeKind::Ellipse:
            return frameHeight / SQRT2;
        default:
            return frameHeight - 2.0 * LABEL_PADDING;
    }
}

double heightToFit(ShapeKind kind, double textHeight) {
    switch (kind) {
        case ShapeKind::Diamond:
            return textHeight * 2.0;
        case ShapeKind::Ellipse:
            return textHeight * SQRT2;
        default:
            return textHeight + 2.0 * LABEL_PADDING;
    }
}

auto linearLabelBox(const OutlinePath& body) -> LabelBox {
    LabelBox box;
    box.wrapWidth = LINEAR_LABEL_MAX_WIDTH;
    box.angle = 0;
    const auto& pts = body.pts;
    if (pts.empty()) {
        return box;
    }
    double total = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        total += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    }
    box.centre = pts.front();
    double remaining = total / 2.0;
    for (size_t i = 1; i < pts.size(); ++i) {
        const double len = std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
        if (len >= remaining && len > 0) {
            const double t = remaining / len;
            box.centre = {pts[i - 1].x + (pts[i].x - pts[i - 1].x) * t, pts[i - 1].y + (pts[i].y - pts[i - 1].y) * t};
            return box;
        }
        remaining -= len;
        box.centre = pts[i];
    }
    return box;
}

bool sameLabel(const Text* a, const Text* b) {
    if (!a || !b) {
        return a == b;
    }
    return a->getText() == b->getText() && a->serializeStyleRuns() == b->serializeStyleRuns() &&
           a->getFont().getName() == b->getFont().getName() && a->getFont().getSize() == b->getFont().getSize() &&
           a->getColor() == b->getColor() &&
           static_cast<TextAlignment::Value>(a->getAlign()) == static_cast<TextAlignment::Value>(b->getAlign()) &&
           a->getJustify() == b->getJustify();
}
}  // namespace xoj::shape
