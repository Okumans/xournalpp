#include "ShapeHitTest.h"

#include <algorithm>  // for max
#include <cstddef>    // for size_t

#include "util/Point.h"  // for Point

#include "Shape.h"          // for Shape
#include "ShapeGeometry.h"  // for distanceToOutline, containsPoint
#include "ShapeTypes.h"     // for ShapeStyle

namespace xoj::shape {

xoj::interaction::Hit hitTest(const Shape& s, double x, double y, double zoom, xoj::interaction::HitPurpose purpose) {
    using xoj::interaction::Hit;
    using xoj::interaction::HitKind;
    using xoj::interaction::HitPurpose;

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
        if (!containsPoint(paths[0], p)) {
            return Hit::none();
        }
        // Drawn as a fill? An invisible fill (zero alpha, or zero opacity) must not make the shape look hollow
        // and still be clickable.
        const bool solid = style.fill && style.fill->alpha > 0 && style.opacity > 0.0;
        if (solid) {
            // Rank below a real outline or stroke hit nearby; an opaque fill hides what lies behind it
            const bool opaque = style.fill->alpha == 255 && style.opacity >= 1.0;
            return {HitKind::Outline, tol, opaque};
        }
        return purpose == HitPurpose::Activate ? Hit{HitKind::Interior, d} : Hit::none();
    }

    // Arrow heads that are drawn solid (triangle, dot): their whole area is ink, however thin the stroke
    for (std::size_t i = 1; i < paths.size(); ++i) {
        if (paths[i].fillable && paths[i].closed && containsPoint(paths[i], p)) {
            return {HitKind::Outline, 0.0};
        }
    }
    return Hit::none();
}

}  // namespace xoj::shape
