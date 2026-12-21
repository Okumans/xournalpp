#include "ShapeStyleModel.h"

#include <algorithm>  // for clamp
#include <cmath>      // for abs, isfinite

#include "control/ToolEnums.h"       // for ToolSize
#include "model/Shape.h"             // for Shape
#include "model/ShapeLabelLayout.h"  // for MAX_LABEL_FONT_SIZE
#include "model/Text.h"              // for Text

namespace xoj::shapestyle {

static bool hasCorners(ShapeKind k) { return k == ShapeKind::Rectangle || k == ShapeKind::Diamond; }
static bool hasHeads(ShapeKind k) { return k == ShapeKind::Line || k == ShapeKind::Arrow; }

ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const ShapeStyleEdit& edit) {
    if (edit.color) {
        look.color = *edit.color;
        look.color.alpha = 0xff;
    }
    if (edit.fill) {
        look.style.fill = *edit.fill;
    }
    if (edit.fillAlpha && look.style.fill) {
        look.style.fill->alpha = *edit.fillAlpha;
    }
    if (edit.width && std::isfinite(*edit.width) && *edit.width > 0) {
        look.style.width = *edit.width;
    }
    if (edit.lineStyle) {
        look.style.lineStyle = *edit.lineStyle;
    }
    if (edit.corners && hasCorners(kind)) {
        look.style.corners = *edit.corners;
    }
    if (edit.pathMode && !isClosedKind(kind)) {
        look.style.pathMode = *edit.pathMode;
    }
    if (hasHeads(kind)) {
        if (edit.startHead) {
            look.style.startHead = *edit.startHead;
        }
        if (edit.endHead) {
            look.style.endHead = *edit.endHead;
        }
    }
    if (edit.opacity) {
        look.style.opacity = clampShapeOpacity(*edit.opacity);
    }
    return look;
}

void applyLabelEdit(ShapeKind kind, Text& label, const ShapeStyleEdit& edit) {
    const size_t end = label.getText().size();
    if (edit.labelSize && std::isfinite(*edit.labelSize) && *edit.labelSize > 0) {
        const double size = std::min(*edit.labelSize, xoj::shape::MAX_LABEL_FONT_SIZE);
        // The base font first: a run that then has the base font and nothing else is dropped
        label.setFont(Text::withSize(label.getFont(), size));
        label.setFontSize(0, end, size);
    }
    if (edit.labelAlignment && isClosedKind(kind)) {
        label.setAlignment(*edit.labelAlignment);
    }
    if (edit.labelColor) {
        Color c = *edit.labelColor;
        c.alpha = 0xff;
        // The base colour first: a run with that colour is made inherit
        label.setColor(c);
        label.setColorRange(0, end, c);
    }
}

ShapeStyleEdit allowedSelectionEdit(ShapeStyleEdit edit, bool labelEditorOpen) {
    if (labelEditorOpen) {
        edit.labelSize.reset();
        edit.labelAlignment.reset();
        edit.labelColor.reset();
    }
    return edit;
}

/// The value of `get` over all shapes, or nullopt if they differ
template <class Get>
static auto uniform(const std::vector<const Shape*>& shapes, Get get) -> Mixed<decltype(get(*shapes.front()))> {
    if (shapes.empty()) {
        return std::nullopt;
    }
    auto first = get(*shapes.front());
    for (const Shape* s: shapes) {
        if (!(get(*s) == first)) {
            return std::nullopt;
        }
    }
    return first;
}

ShapeStyleSummary summarize(const std::vector<const Shape*>& shapes) {
    ShapeStyleSummary s;
    s.count = shapes.size();
    if (shapes.empty()) {
        return s;
    }
    s.allClosed = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return isClosedKind(p->getKind()); });
    s.allCornered = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return hasCorners(p->getKind()); });
    s.allLinear = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return !isClosedKind(p->getKind()); });
    s.showHeads = s.allLinear;
    s.color = uniform(shapes, [](const Shape& p) { return p.getColor(); });
    s.fill = uniform(shapes, [](const Shape& p) { return p.getStyle().fill; });
    s.width = uniform(shapes, [](const Shape& p) { return p.getStyle().width; });
    s.lineStyle = uniform(shapes, [](const Shape& p) { return p.getStyle().lineStyle; });
    s.corners = uniform(shapes, [](const Shape& p) { return p.getStyle().corners; });
    s.pathMode = uniform(shapes, [](const Shape& p) { return p.getStyle().pathMode; });
    s.startHead = uniform(shapes, [](const Shape& p) { return p.getStyle().startHead; });
    s.endHead = uniform(shapes, [](const Shape& p) { return p.getStyle().endHead; });
    s.opacity = uniform(shapes, [](const Shape& p) { return p.getStyle().opacity; });
    s.hasLabel = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return p->getLabel() != nullptr; });
    if (s.hasLabel) {
        s.labelSize = uniform(shapes, [](const Shape& p) { return p.getLabel()->getFontSize(); });
        s.labelAlignment = uniform(
                shapes, [](const Shape& p) { return static_cast<TextAlignment::Value>(p.getLabel()->getAlign()); });
        s.labelColor = uniform(shapes, [](const Shape& p) {
            Color c = p.getLabel()->getColor();
            c.alpha = 0xff;
            return c;
        });
    }
    return s;
}

std::vector<StyleGroup> visibleGroups(RowMode mode, const ShapeStyleSummary& s) {
    std::vector<StyleGroup> groups;
    if (mode == RowMode::Hidden || (mode == RowMode::Selection && s.count == 0)) {
        return groups;
    }
    groups.push_back(StyleGroup::Stroke);
    if (s.allClosed) {
        groups.push_back(StyleGroup::Fill);
    }
    groups.push_back(StyleGroup::Width);
    groups.push_back(StyleGroup::LineStyle);
    if (s.allCornered) {
        groups.push_back(StyleGroup::Corners);
    }
    if (s.allLinear) {
        groups.push_back(StyleGroup::Path);
    }
    if (s.showHeads) {
        groups.push_back(StyleGroup::Heads);
    }
    if (mode == RowMode::Selection && s.hasLabel) {
        groups.push_back(StyleGroup::Text);
    }
    groups.push_back(StyleGroup::Opacity);
    if (mode == RowMode::Selection) {
        groups.push_back(StyleGroup::Order);
    }
    return groups;
}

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

}  // namespace xoj::shapestyle
