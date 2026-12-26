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

auto SelectionTransform::matrix() const -> xoj::util::Matrix {
    using xoj::util::Matrix;
    Matrix m = Matrix::TRANSLATION(this->mx, this->my);
    if (this->scale) {
        m = Matrix::TRANSLATION(this->sx0, this->sy0).scale(this->fx, this->fy).translate(-this->sx0, -this->sy0) * m;
    }
    if (this->rotate) {
        m = Matrix::TRANSLATION(this->rx, this->ry).rotate(this->angle).translate(-this->rx, -this->ry) * m;
    }
    return m;
}

auto SelectionFrame::extent() const -> Range {
    const double cx = this->snapped.x + this->snapped.width / 2;
    const double cy = this->snapped.y + this->snapped.height / 2;
    const auto turned = xoj::util::Matrix::TRANSLATION(cx, cy).rotate(this->rotation).translate(-cx, -cy);
    Range range;
    for (const double x: {this->bounds.x, this->bounds.x + this->bounds.width}) {
        for (const double y: {this->bounds.y, this->bounds.y + this->bounds.height}) {
            range.addPoint(turned * xoj::util::Point<double>(x, y));
        }
    }
    return range;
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
