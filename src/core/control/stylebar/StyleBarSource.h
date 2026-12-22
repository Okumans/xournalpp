/*
 * Xournal++
 *
 * What the style bar reads and writes: implemented by StyleBarController, faked in tests
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>  // for function

#include "control/stylebar/StyleBarModel.h"  // for StyleBarState, StyleEdit

namespace xoj::stylebar {

class StyleBarSource {
public:
    virtual ~StyleBarSource() = default;

    virtual StyleBarState state() const = 0;
    virtual void apply(const StyleEdit& edit) = 0;
    /// A new listener replaces the old one; an empty function unsubscribes
    virtual void setStateListener(std::function<void()> cb) = 0;
};

}  // namespace xoj::stylebar
