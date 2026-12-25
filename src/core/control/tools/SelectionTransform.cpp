#include "SelectionTransform.h"

#include <algorithm>  // for any_of
#include <cmath>      // for abs, isfinite

#include "model/Element.h"        // for Element
#include "model/Shape.h"          // for Shape
#include "model/ShapeGeometry.h"  // for Frame

void SelectionTransform::apply(Element& e) const {
    if (this->mx != 0 || this->my != 0) {
        e.move(this->mx, this->my);
    }
    if (this->scale) {
        e.scale(this->sx0, this->sy0, this->fx, this->fy, 0, this->restoreLineWidth);
    }
    if (this->rotate) {
        e.rotate(this->rx, this->ry, this->angle);
    }
}

bool SelectionTransform::isIdentity() const { return this->mx == 0 && this->my == 0 && !this->scale && !this->rotate; }

std::optional<SelectionScale> scaleBetween(const xoj::util::Rectangle<double>& from,
                                           const xoj::util::Rectangle<double>& fromSnapped,
                                           const xoj::util::Rectangle<double>& to,
                                           const xoj::util::Rectangle<double>& toSnapped, double rotation) {
    if ((to.width == from.width && to.height == from.height) || from.width == 0.0 || from.height == 0.0) {
        return std::nullopt;
    }
    SelectionScale scale;
    scale.fx = to.width / from.width;
    scale.fy = to.height / from.height;

    const double cos = std::cos(rotation), sin = std::sin(rotation);
    const double fromX = fromSnapped.x + fromSnapped.width / 2, fromY = fromSnapped.y + fromSnapped.height / 2;
    const double toX = toSnapped.x + toSnapped.width / 2, toY = toSnapped.y + toSnapped.height / 2;
    // Where the old middle of the frame goes: turned back about the old middle, resized, turned about the new one
    const double x = to.x + (fromX - from.x) * scale.fx - toX, y = to.y + (fromY - from.y) * scale.fy - toY;
    const double movedX = toX + cos * x - sin * y - fromX, movedY = toY + sin * x + cos * y - fromY;
    // The point this leaves where it is, along the turned axes from the old middle
    const double u = scale.fx != 1.0 ? (cos * movedX + sin * movedY) / (1.0 - scale.fx) : 0.0;
    const double v = scale.fy != 1.0 ? (cos * movedY - sin * movedX) / (1.0 - scale.fy) : 0.0;
    scale.x0 = fromX + cos * u - sin * v;
    scale.y0 = fromY + sin * u + cos * v;
    return scale;
}

namespace {
bool allLabelsFit(std::span<const Shape* const> labelled, const SelectionTransform& t) {
    if (!t.scale) {
        return true;
    }
    // Labelled shapes cannot be mirrored through zero (ruling 13)
    if (t.fx <= 0.0 || t.fy <= 0.0 || !std::isfinite(t.fx) || !std::isfinite(t.fy)) {
        return false;
    }
    for (const Shape* s: labelled) {
        if (!s || !s->isClosed() || !s->getLabel()) {
            continue;
        }
        // Apply move, then scale about (sx0, sy0) without forcing label growth.
        // Shifting the scale origin by (-mx, -my) is equivalent to moving the shape first.
        xoj::shape::Frame scaled = s->scaledFrame(t.sx0 - t.mx, t.sy0 - t.my, t.fx, t.fy, 0.0);
        scaled.centre.x += t.mx;
        scaled.centre.y += t.my;
        // Rotation does not change wrap width or text height
        if (!s->labelFits(scaled)) {
            return false;
        }
    }
    return true;
}
}  // namespace

double clampScaleForLabels(std::span<const Shape* const> labelled, double requested,
                           const std::function<SelectionTransform(double)>& transformAt) {
    if (!std::isfinite(requested) || requested == 1.0) {
        return std::isfinite(requested) ? requested : 1.0;
    }
    if (labelled.empty()) {
        return requested;
    }
    const bool hasLabelled = std::any_of(labelled.begin(), labelled.end(),
                                         [](const Shape* s) { return s && s->isClosed() && s->getLabel(); });
    if (!hasLabelled) {
        return requested;
    }
    if (requested > 0.0 && allLabelsFit(labelled, transformAt(requested))) {
        return requested;
    }
    // If the current state (factor = 1) already does not fit, allow growing and prevent shrinking further
    if (!allLabelsFit(labelled, transformAt(1.0))) {
        return requested >= 1.0 ? requested : 1.0;
    }

    constexpr int ITERATIONS = 24;
    if (requested <= 1.0) {
        // Clamp against shrinking (and prevent mirroring through zero when requested <= 0)
        double lo = requested <= 0.0 ? 0.0 : requested;
        double hi = 1.0;
        for (int i = 0; i < ITERATIONS; ++i) {
            const double mid = 0.5 * (lo + hi);
            if (mid > 0.0 && allLabelsFit(labelled, transformAt(mid))) {
                hi = mid;
            } else {
                lo = mid;
            }
        }
        return hi;
    } else {
        double lo = 1.0;
        double hi = requested;
        for (int i = 0; i < ITERATIONS; ++i) {
            const double mid = 0.5 * (lo + hi);
            if (allLabelsFit(labelled, transformAt(mid))) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        return lo;
    }
}
