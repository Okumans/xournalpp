/*
 * Xournal++
 *
 * Style bar context of a non-empty EditSelection. Priority 2 (behind TextEditorStyleProvider).
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>        // for array
#include <cstddef>      // for size_t
#include <optional>     // for optional
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "control/Tool.h"                       // for Tool
#include "control/stylebar/StyleBarModel.h"     // for StyleBarState, StyleEdit
#include "control/stylebar/StyleBarProvider.h"  // for StyleBarProvider
#include "control/stylebar/StyleContext.h"      // for StyleContext

class Element;

namespace xoj::stylebar {

/// Thickness tables the selection provider uses to match widths back to tool size presets
struct SelectionWidthTables {
    std::array<double, Tool::toolSizes> pen{};
    std::array<double, Tool::toolSizes> highlighter{};
    std::array<double, Tool::toolSizes> shape{};

    /// By the name of the tool, see ElementKind::styleTool
    auto find(std::string_view tool) const -> std::optional<std::array<double, Tool::toolSizes>>;
};

/// Pure state builder for a list of selected elements (no dependency on Control/MainWindow).
StyleBarState makeSelectionState(const std::vector<const Element*>& elements, const SelectionWidthTables& tables,
                                 bool labelEditorOpen = false, size_t targetKey = 0);

class SelectionStyleProvider: public StyleBarProvider {
public:
    explicit SelectionStyleProvider(const StyleContext& context);

    bool isActive() const override;
    StyleBarState state() const override;
    void apply(const StyleEdit& edit) override;

private:
    StyleContext context;
};

}  // namespace xoj::stylebar
