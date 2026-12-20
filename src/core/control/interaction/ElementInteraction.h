/*
 * Xournal++
 *
 * Per-element behaviour of the select tools: what counts as a click on an element, and what a double-click on it
 * does. Each element kind (and closed vs linear shapes) has one implementation, resolved by interactionFor().
 *
 * An implementation only answers for its own element. The policy across elements (which layers, nearest Outline hit
 * wins, an opaque fill hides what lies behind it, Interior only as a fallback) lives in one place: pickAt() (PickAt.h).
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/ToolEnums.h"  // for ToolType

#include "HitResult.h"  // for Hit, HitKind, HitPurpose

class Element;
class XojPageView;
struct PositionInputData;

namespace xoj::interaction {

/// Hit radius of the classic rule (strokes, text, images), in page coordinates, for a click or a drag.
constexpr double CLASSIC_PICK_RADIUS = 0.5;
/// Hit radius of the classic rule for a double-click on an element that is already selected.
constexpr double CLASSIC_ACTIVATE_RADIUS = 5.0;

struct HitContext {
    double zoom;
    /// Reserved for per-tool hit rules (phase 4); no implementation reads it yet
    ToolType tool;
    HitPurpose purpose = HitPurpose::Pick;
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
    /// Each implementation picks its own radius for ctx.purpose; Interior is only ever returned for Activate.
    /// Default: intersectsArea + distanceTo < CLASSIC_PICK_RADIUS (CLASSIC_ACTIVATE_RADIUS) gives an Outline hit.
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
