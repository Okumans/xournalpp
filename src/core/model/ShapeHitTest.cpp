#include "ShapeHitTest.h"

#include <algorithm>  // for max
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits

#include "util/Point.h"      // for Point
#include "util/Rectangle.h"  // for Rectangle

#include "Shape.h"          // for Shape
#include "ShapeGeometry.h"  // for distanceToOutline, containsPoint
#include "ShapeTypes.h"     // for ShapeStyle
#include "Text.h"           // for Text

namespace xoj::shape {

namespace {
/// A press on the label's text picks the shape, closed or linear. It ranks like a fill-only hit, below a real
/// outline nearby, and hides nothing.
bool onLabelText(const Shape& s, double x, double y) {
    const Text* label = s.getLabel();
    return label && label->getBoundingBox().contains(xoj::util::Point<double>(x, y));
}
}  // namespace

xoj::interaction::Hit hitTest(const Shape& s, double x, double y, double zoom, xoj::interaction::HitPurpose purpose,
                              double bindSnapPx) {
    using xoj::interaction::Hit;
    using xoj::interaction::HitKind;
    using xoj::interaction::HitPurpose;

    // A shape with zero opacity draws nothing at all (outline, fill, heads and label): there is nothing to click on.
    // Lasso and box selection do not go through here and still pick it.
    if (s.getStyle().opacity <= 0.0) {
        return Hit::none();
    }

    if (purpose == HitPurpose::Bind) {
        if (!s.isClosed()) {
            return Hit::none();
        }
        const double bindTol = bindSnapPx / (zoom > 0.0 ? zoom : 1.0);
        if (!s.intersectsArea(x - bindTol, y - bindTol, 2. * bindTol, 2. * bindTol)) {
            return Hit::none();
        }
        const auto outlinePtr = s.getOutline();
        const auto& paths = *outlinePtr;
        if (paths.empty()) {
            return Hit::none();
        }
        const P p(x, y);
        const ShapeStyle& style = s.getStyle();
        const double d = std::max(distanceToOutline(paths, p) - style.width / 2.0, 0.0);
        const bool inside = containsPoint(paths[0], p);
        // An opaque fill hides shapes behind it even when the pointer is inside the non-binding interior.
        const bool opaque = inside && style.fill && style.fill->alpha == 255 && style.opacity >= 1.0;
        if (d >= bindTol) {
            return opaque ? Hit{HitKind::None, std::numeric_limits<double>::infinity(), true} : Hit::none();
        }
        return {HitKind::Outline, d, opaque};
    }

    const double tol = HIT_TOLERANCE_PX / (zoom > 0.0 ? zoom : 1.0);

    // Rough check first, to avoid computing the distance to every segment. The bounding box includes the stroke.
    if (!s.intersectsArea(x - tol, y - tol, 2. * tol, 2. * tol)) {
        return Hit::none();
    }

    const auto outlinePtr = s.getOutline();
    const auto& paths = *outlinePtr;
    if (paths.empty()) {
        return Hit::none();
    }
    const P p(x, y);
    const ShapeStyle& style = s.getStyle();

    const double d = std::max(distanceToOutline(paths, p) - style.width / 2.0, 0.0);
    if (d < tol) {
        return {HitKind::Outline, d};
    }

    if (s.isClosed()) {
        const bool inside = containsPoint(paths[0], p);
        // Drawn as a fill? An invisible fill (zero alpha) must not make the shape look hollow and still be clickable.
        const bool solid = style.fill && style.fill->alpha > 0;
        if (inside && solid) {
            // Rank below a real outline or stroke hit nearby; an opaque fill hides what lies behind it
            const bool opaque = style.fill->alpha == 255 && style.opacity >= 1.0;
            return {HitKind::Outline, tol, opaque};
        }
        if (onLabelText(s, x, y)) {  // also where a long word sticks out of the shape
            return {HitKind::Outline, tol, false};
        }
        if (!inside) {
            return Hit::none();
        }
        return purpose == HitPurpose::Activate ? Hit{HitKind::Interior, d} : Hit::none();
    }

    // Arrow heads that are drawn solid (triangle, dot): their whole area is ink, however thin the stroke
    for (std::size_t i = 1; i < paths.size(); ++i) {
        if (paths[i].fillable && paths[i].closed && containsPoint(paths[i], p)) {
            return {HitKind::Outline, 0.0};
        }
    }
    if (onLabelText(s, x, y)) {
        return {HitKind::Outline, tol, false};
    }
    return Hit::none();
}

}  // namespace xoj::shape
