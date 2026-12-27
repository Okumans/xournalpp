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
#include "control/stylebar/StyleContext.h"      // for StyleContext


namespace xoj::stylebar {

class ToolStyleProvider: public StyleBarProvider {
public:
    explicit ToolStyleProvider(const StyleContext& context);

    /// True only when the toolbar-selected tool has a style bar (Shape, Pen, Highlighter, Eraser, Text)
    bool isActive() const override;
    StyleBarState state() const override;
    void apply(const StyleEdit& edit) override;

private:
    StyleContext context;
};

}  // namespace xoj::stylebar
