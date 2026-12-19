/*
 * Xournal++
 *
 * The result of a click hit-test on an element. No dependencies, so pure model code can use it.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>  // for numeric_limits

namespace xoj::interaction {

enum class HitKind {
    None,
    /// On the element (its stroke, or its filled area). Counts for clicks, drags and double-clicks.
    Outline,
    /// Inside a hollow closed shape. Only reported for HitPurpose::Activate, never for a click or a drag.
    Interior
};

/// Why the caller asks. A click or a drag picks an element (Pick); a double-click on an already selected element
/// activates it (Activate). Activate may be more generous than Pick.
enum class HitPurpose { Pick, Activate };

struct Hit {
    HitKind kind = HitKind::None;
    /// Distance from the press to the element in page coordinates; the caller prefers the nearest Outline hit.
    double distance = std::numeric_limits<double>::infinity();
    /// The press is on an opaque area that hides whatever lies behind it: a front-to-back search stops here.
    bool occludes = false;

    static constexpr Hit none() { return {}; }
    bool isOutline() const { return kind == HitKind::Outline; }
};

}  // namespace xoj::interaction
