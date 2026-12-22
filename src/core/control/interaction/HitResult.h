/*
 * Xournal++
 *
 * The result of a click hit-test on an element. No dependencies, so pure model code can use it.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <limits>   // for numeric_limits

namespace xoj::interaction {

enum class HitKind {
    None,
    /// On the element (its stroke, or its filled area). Counts for clicks, drags and double-clicks.
    Outline,
    /// Inside a hollow closed shape. Only reported for HitPurpose::Activate, never for a click or a drag.
    Interior,
    /// On one of the handles of a selected element (an endpoint dot, ...). Only pickAt() reports it, from the handle
    /// sets it is given; an element's hitTest() never does.
    Handle
};

/// Why the caller asks. A click or a drag picks an element (Pick); a double-click on an already selected element
/// activates it (Activate); binding an arrow or line end searches closed shapes within BIND_SNAP_PX (Bind).
enum class HitPurpose { Pick, Activate, Bind };

/// How close to a closed shape's outline an arrow or line end snaps to bind, in screen pixels (divided by zoom).
constexpr double BIND_SNAP_PX = 16.0;
/// Larger release/stickiness radius for an already-locked binding target, in screen pixels (divided by zoom).
constexpr double BIND_HYSTERESIS_PX = 24.0;

struct Hit {
    HitKind kind = HitKind::None;
    /// Distance from the press to the element in page coordinates; the caller prefers the nearest Outline hit.
    double distance = std::numeric_limits<double>::infinity();
    /// The press is on an opaque area that hides whatever lies behind it: a front-to-back search stops here.
    bool occludes = false;
    /// For HitKind::Handle: the index of the handle in its HandleSet's `handles` (see PickAt.h)
    std::size_t handle = 0;

    static constexpr Hit none() { return {}; }
    bool isOutline() const { return kind == HitKind::Outline; }
};

}  // namespace xoj::interaction
