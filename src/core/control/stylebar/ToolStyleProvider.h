/*
 * Xournal++
 *
 * Style bar context of the tool selected in the toolbar. Priority 3 (lowest).
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "control/stylebar/StyleBarModel.h"     // for StyleBarState, StyleEdit
#include "control/stylebar/StyleBarProvider.h"  // for StyleBarProvider

class Control;

namespace xoj::stylebar {

class ToolStyleProvider: public StyleBarProvider {
public:
    explicit ToolStyleProvider(Control* control);

    /// True only when the toolbar-selected tool has a style bar (Shape, Pen, Highlighter, Eraser, Text)
    bool isActive() const override;
    StyleBarState state() const override;
    void apply(const StyleEdit& edit) override;

private:
    Control* control;
};

}  // namespace xoj::stylebar
