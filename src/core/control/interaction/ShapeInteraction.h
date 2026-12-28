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

#include "model/AngleSnap.h"  // for snapAngleAbout

#include "ElementInteraction.h"

namespace xoj::interaction {

/// Shift on an endpoint drag snaps the direction from the other end to multiples of 15 degrees, as when drawing
using xoj::shape::snapAngleAbout;

/// Rectangle, diamond, ellipse. A click hits the stroke within a screen-pixel tolerance, the area of a filled shape,
/// or the label's text. The rest of the inside of a hollow shape is an Interior hit for a double-click and nothing for
/// a click. A double-click edits the label.
class ClosedShapeInteraction final: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    std::vector<xoj::view::LinkedWords> linkedWords(const Element& e) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
    /// Never cut in pieces: it is no stroke
    EraserEffect eraserEffect(const Element&) const override { return EraserEffect::Whole; }
};

/// What lines and arrows share. A click hits the body or a head within a screen-pixel tolerance, or the label's text.
/// A double-click on a bend point removes it; otherwise edits the label. A selected line or arrow has the Handles look:
/// a dot on each end and bend point, plus midpoint insertion handles on segments. Not used on its own:
/// LineInteraction and ArrowInteraction are the kinds.
class LinearShapeInteraction: public ElementInteraction {
public:
    Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const override;
    std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const override;
    std::vector<xoj::view::LinkedWords> linkedWords(const Element& e) const override;
    bool activate(const Element& e, const ActivateContext& ctx) const override;
    /// Never cut in pieces: it is no stroke
    EraserEffect eraserEffect(const Element&) const override { return EraserEffect::Whole; }
    SelectionLook selectionLook(const Element& e) const override;
    std::vector<ElementHandle> handles(const Element& e) const override;
    std::unique_ptr<HandleDrag> beginHandleDrag(Element& e, const ElementHandle& h,
                                                const HandleDragContext& ctx) const override;
    HandleDragResult removeHandle(Element& e, const ElementHandle& h, const HandleDragContext& ctx) const override;

protected:
    LinearShapeInteraction() = default;
};

/// ShapeKind::Line
class LineInteraction final: public LinearShapeInteraction {};

/// ShapeKind::Arrow (single and double headed)
class ArrowInteraction final: public LinearShapeInteraction {};

}  // namespace xoj::interaction
