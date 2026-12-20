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

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Rectangle, diamond, ellipse. A click hits the stroke within a screen-pixel tolerance, the area of a filled shape,
/// or the label's text. The rest of the inside of a hollow shape is an Interior hit for a double-click and nothing for
/// a click. A double-click edits the label.
class ClosedShapeInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
};

/// What lines and arrows share. A click hits the body or a head within a screen-pixel tolerance, or the label's text.
/// A double-click edits the label. Not used on its own: LineInteraction and ArrowInteraction are the kinds.
class LinearShapeInteraction: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;

protected:
    LinearShapeInteraction() = default;
};

/// ShapeKind::Line
class LineInteraction final: public LinearShapeInteraction {};

/// ShapeKind::Arrow (single and double headed)
class ArrowInteraction final: public LinearShapeInteraction {};

}  // namespace xoj::interaction
