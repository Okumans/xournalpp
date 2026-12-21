/*
 * Xournal++
 *
 * One context of the style bar (text editor, selection, tool). The StyleBarController asks them in priority order.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/stylebar/StyleBarModel.h"  // for StyleBarState, StyleEdit

namespace xoj::stylebar {

class StyleBarProvider {
public:
    virtual ~StyleBarProvider() = default;

    /// Whether this context applies now: the first active provider owns the bar
    virtual bool isActive() const = 0;
    /// Only meaningful when isActive(). Its groups are finalized (see finalizeGroups).
    virtual StyleBarState state() const = 0;
    /// Only meaningful when isActive()
    virtual void apply(const StyleEdit& edit) = 0;
};

}  // namespace xoj::stylebar
