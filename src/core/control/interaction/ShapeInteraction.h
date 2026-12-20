/*
 * Xournal++
 *
 * Select-tool behaviour of live shapes, one implementation per kind group: closed (rectangle, diamond, ellipse), line
 * and arrow. interactionFor(ShapeKind) maps each kind to one of them.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <numbers>  // for pi

#include "util/Point.h"  // for Point

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Shift on an endpoint drag snaps the direction from the other end to multiples of this angle (15 degrees)
constexpr double ENDPOINT_ANGLE_STEP = std::numbers::pi / 12.0;

/// `p` turned about `anchor` to the nearest multiple of `step` radians (measured from the x axis), at the same
/// distance from `anchor`. `anchor` itself stays where it is.
xoj::util::Point<double> snapAngleAbout(xoj::util::Point<double> anchor, xoj::util::Point<double> p,
                                        double step = ENDPOINT_ANGLE_STEP);

/// Rectangle, diamond, ellipse. A click hits the stroke within a screen-pixel tolerance, the area of a filled shape,
/// or the label's text. The rest of the inside of a hollow shape is an Interior hit for a double-click and nothing for
/// a click. A double-click edits the label.
class ClosedShapeInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
};

/// What lines and arrows share. A click hits the body or a head within a screen-pixel tolerance, or the label's text.
/// A double-click edits the label. A selected line or arrow has the Handles look: a dot on each end, which drags that
/// end alone (the other end stays; Shift snaps the angle about it, the grid snaps the end). Not used on its own:
/// LineInteraction and ArrowInteraction are the kinds.
class LinearShapeInteraction: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
    SelectionLook selectionLook(const Element& e) const override;
    std::vector<ElementHandle> handles(const Element& e) const override;
    std::unique_ptr<HandleDrag> beginHandleDrag(Element& e, const ElementHandle& h,
                                                const HandleDragContext& ctx) const override;

protected:
    LinearShapeInteraction() = default;
};

/// ShapeKind::Line
class LineInteraction final: public LinearShapeInteraction {};

/// ShapeKind::Arrow (single and double headed)
class ArrowInteraction final: public LinearShapeInteraction {};

}  // namespace xoj::interaction
