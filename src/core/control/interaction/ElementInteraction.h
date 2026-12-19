/*
 * Xournal++
 *
 * Per-element behaviour of the select tools: what counts as a click on an element, and what a double-click on it
 * does. Each element kind (and closed vs linear shapes) has one implementation, resolved by interactionFor().
 *
 * Callers do one interactionFor() lookup per gesture and keep the policy across elements (topmost first, Outline
 * before Interior, nearest wins); an implementation only answers for its own element.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>  // for numeric_limits

#include "control/ToolEnums.h"  // for ToolType

class Element;
class XojPageView;
struct PositionInputData;

namespace xoj::interaction {

/// Click distance from an element's edge, in page coordinates, for elements that keep the classic rule.
constexpr double DEFAULT_HIT_RADIUS = 0.5;

enum class HitKind {
    None,
    /// On the element (its stroke, or its filled area). Counts for clicks, drags and double-clicks.
    Outline,
    /// Inside a hollow closed shape. Counts for double-clicks only, never for a click or a drag.
    Interior
};

struct Hit {
    HitKind kind = HitKind::None;
    /// Distance from the press to the element in page coordinates; the caller prefers the nearest Outline hit.
    double distance = std::numeric_limits<double>::infinity();

    static constexpr Hit none() { return {}; }
    bool isOutline() const { return kind == HitKind::Outline; }
};

struct HitContext {
    double zoom;
    ToolType tool;
    /// Radius of the classic rule, in page coordinates. A double-click on an already selected element passes a
    /// wider one. Shapes ignore it: their tolerance is in screen pixels (see xoj::shape::hitTest).
    double classicRadius = DEFAULT_HIT_RADIUS;
};

/// A double-click with a select tool and no modifiers. Lives on the caller's stack for the duration of one
/// activate() call; implementations must not keep any of its references.
struct ActivateContext {
    XojPageView& view;
    const PositionInputData& pos;
    /// The press in page coordinates
    double x;
    double y;
    ToolType tool;
};

class ElementInteraction {
public:
    ElementInteraction() = default;
    ElementInteraction(const ElementInteraction&) = delete;
    ElementInteraction& operator=(const ElementInteraction&) = delete;
    virtual ~ElementInteraction() = default;

    /// Click/press hit at (x, y) in page coordinates.
    /// Default: intersectsArea + distanceTo < ctx.classicRadius gives an Outline hit.
    virtual Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const;

    /// Double-click with a select tool on an element hit by the caller. Default: does nothing.
    /// The returned bool (true = handled) is advisory: the caller has nothing else to try and ignores it.
    /// Ending the selection (e.g. to open an editor) may free `e`: do not touch it after that.
    virtual bool activate(const Element& e, const ActivateContext& ctx) const;
};

/// The interaction for this element. Never null; the instances live for the whole program.
/// ELEMENT_SHAPE resolves to the closed or the linear shape interaction by kind.
const ElementInteraction& interactionFor(const Element& e);

}  // namespace xoj::interaction
