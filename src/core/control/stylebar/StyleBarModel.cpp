#include "StyleBarModel.h"

#include <cmath>  // for abs

#include "control/ToolEnums.h"       // for ToolSize

namespace xoj::stylebar {

StyleEdit allowedSelectionEdit(StyleEdit edit, bool labelEditorOpen) {
    if (labelEditorOpen) {
        edit.fontSize.reset();
        edit.textAlignment.reset();
        edit.textColor.reset();
    }
    return edit;
}

std::vector<StyleGroup> visibleGroups(const StyleBarState& s) {
    std::vector<StyleGroup> groups;
    if (s.kind == ContextKind::Hidden) {
        return groups;
    }
    if (s.showStroke) {
        groups.push_back(StyleGroup::Stroke);
    }
    if (s.fillMode != FillMode::None) {
        groups.push_back(StyleGroup::Fill);
    }
    if (s.showEraserMode) {
        groups.push_back(StyleGroup::EraserMode);
    }
    if (s.showWidth) {
        groups.push_back(StyleGroup::Width);
    }
    if (s.showLineStyle) {
        groups.push_back(StyleGroup::LineStyle);
    }
    if (s.showDrawingMode) {
        groups.push_back(StyleGroup::DrawingMode);
    }
    if (s.allCornered) {
        groups.push_back(StyleGroup::Corners);
    }
    if (s.allLinear) {
        groups.push_back(StyleGroup::Path);
    }
    if (s.showHeads) {
        groups.push_back(StyleGroup::Heads);
    }
    if (s.showFont) {
        groups.push_back(StyleGroup::Font);
    }
    if (s.showTextStyle) {
        groups.push_back(StyleGroup::TextStyle);
    }
    if (s.showTextColor) {
        groups.push_back(StyleGroup::TextColor);
    }
    if (s.showTextAlign || s.showTextJustify) {
        groups.push_back(StyleGroup::TextAlign);
    }
    if (s.showOpacity) {
        groups.push_back(StyleGroup::Opacity);
    }
    if (s.canLink) {
        groups.push_back(StyleGroup::Link);
    }
    if (s.align) {
        groups.push_back(StyleGroup::Align);
    }
    if (s.canOrder) {
        groups.push_back(StyleGroup::Order);
    }
    return groups;
}

void finalizeGroups(StyleBarState& state) { state.groups = visibleGroups(state); }

std::optional<ToolSize> matchToolSize(double width, const std::array<double, Tool::toolSizes>& thickness) {
    constexpr double eps = 1e-6;
    for (int i = TOOL_SIZE_VERY_FINE; i <= TOOL_SIZE_VERY_THICK; ++i) {
        if (std::abs(width - thickness[static_cast<size_t>(i)]) < eps) {
            return static_cast<ToolSize>(i);
        }
    }
    return std::nullopt;
}

size_t fittingGroupCount(const std::vector<int>& groupWidths, int spacing, int moreButtonWidth, int available) {
    const size_t total = groupWidths.size();
    // cost(n) = widths of the first n groups plus the gaps between them
    std::vector<long long> cost(total + 1, 0);
    for (size_t n = 1; n <= total; ++n) {
        cost[n] = cost[n - 1] + groupWidths[n - 1] + (n > 1 ? spacing : 0);
    }
    if (cost[total] <= available) {
        return total;
    }
    for (size_t n = total; n-- > 0;) {
        const long long withMore = cost[n] + moreButtonWidth + (n > 0 ? spacing : 0);
        if (withMore <= available) {
            return n;
        }
    }
    return 0;
}

}  // namespace xoj::stylebar
