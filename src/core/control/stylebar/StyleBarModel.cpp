#include "StyleBarModel.h"

#include <algorithm>  // for clamp, all_of
#include <cmath>      // for abs, isfinite
#include <utility>    // for move

#include "control/ToolEnums.h"       // for ToolSize
#include "model/Shape.h"             // for Shape
#include "model/ShapeLabelLayout.h"  // for MAX_LABEL_FONT_SIZE
#include "model/Text.h"              // for Text

namespace xoj::stylebar {

static bool hasCorners(ShapeKind k) { return k == ShapeKind::Rectangle || k == ShapeKind::Diamond; }
static bool hasHeads(ShapeKind k) { return k == ShapeKind::Line || k == ShapeKind::Arrow; }

ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const StyleEdit& edit) {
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

void applyLabelEdit(ShapeKind kind, Text& label, const StyleEdit& edit) {
    const size_t end = label.getText().size();
    if (edit.fontSize && std::isfinite(*edit.fontSize) && *edit.fontSize > 0) {
        const double size = std::min(*edit.fontSize, xoj::shape::MAX_LABEL_FONT_SIZE);
        // The base font first: a run that then has the base font and nothing else is dropped
        label.setFont(Text::withSize(label.getFont(), size));
        label.setFontSize(0, end, size);
    }
    if (edit.textAlignment && isClosedKind(kind)) {
        label.setAlignment(*edit.textAlignment);
    }
    if (edit.textColor) {
        Color c = *edit.textColor;
        c.alpha = 0xff;
        // The base colour first: a run with that colour is made inherit
        label.setColor(c);
        label.setColorRange(0, end, c);
    }
}

StyleEdit allowedSelectionEdit(StyleEdit edit, bool labelEditorOpen) {
    if (labelEditorOpen) {
        edit.fontSize.reset();
        edit.textAlignment.reset();
        edit.textColor.reset();
    }
    return edit;
}

void applyTextEdit(Text& text, const StyleEdit& edit) {
    const size_t end = text.getText().size();
    const auto setBase = [&text](const XojFont& font) { text.setFont(font); };

    if (edit.font) {
        setBase(*edit.font);
        text.setFontRange(0, end, *edit.font);
    }
    if (edit.fontFamily && !edit.fontFamily->empty()) {
        setBase(Text::withFamily(text.getFont(), *edit.fontFamily));
        auto runs = text.getStyleRuns();
        for (auto& run: runs) {
            run.font = Text::withFamily(run.font, *edit.fontFamily);
        }
        text.setStyleRuns(std::move(runs));
    }
    if (edit.fontSize && std::isfinite(*edit.fontSize) && *edit.fontSize > 0) {
        setBase(Text::withSize(text.getFont(), *edit.fontSize));
        text.setFontSize(0, end, *edit.fontSize);
    }
    if (edit.fontSizeDelta && std::isfinite(*edit.fontSizeDelta)) {
        // The runs first: a segment without run takes the base font, which must not be shifted twice
        text.adjustFontSize(0, end, *edit.fontSizeDelta);
        setBase(Text::withSize(text.getFont(), std::max(1.0, text.getFontSize() + *edit.fontSizeDelta)));
    }
    if (edit.bold) {
        setBase(Text::withBold(text.getFont(), *edit.bold));
        text.setBold(0, end, *edit.bold);
    }
    if (edit.italic) {
        setBase(Text::withItalic(text.getFont(), *edit.italic));
        text.setItalic(0, end, *edit.italic);
    }
    const auto setAttribute = [&](const std::optional<bool>& value, Text::InlineAttribute attribute) {
        if (value && end > 0) {
            text.setAttribute(0, end, attribute, *value);
        }
    };
    setAttribute(edit.underline, Text::UNDERLINE);
    setAttribute(edit.strikethrough, Text::STRIKETHROUGH);
    setAttribute(edit.superscript, Text::SUPERSCRIPT);
    setAttribute(edit.subscript, Text::SUBSCRIPT);
    if (edit.textColor) {
        Color c = *edit.textColor;
        c.alpha = 0xff;
        text.setColor(c);
        text.setColorRange(0, end, c);
    }
    if (edit.textHighlight) {
        text.setHighlightRange(0, end, *edit.textHighlight);
    }
    if (edit.textAlignment) {
        text.setAlignment(*edit.textAlignment);
    }
    if (edit.textJustify) {
        text.setJustify(*edit.textJustify);
    }
}

StyleBarState summarize(const std::vector<const Shape*>& shapes) {
    StyleBarState s;
    s.count = shapes.size();
    s.shapeCount = shapes.size();
    if (shapes.empty()) {
        return s;
    }
    s.hasShapes = true;
    s.allClosed = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return isClosedKind(p->getKind()); });
    s.allCornered = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return hasCorners(p->getKind()); });
    s.allLinear = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return !isClosedKind(p->getKind()); });
    s.showHeads = s.allLinear;
    s.color = uniform(shapes, [](const Shape* p) { return p->getColor(); });
    s.fill = uniform(shapes, [](const Shape* p) { return p->getStyle().fill; });
    s.width = uniform(shapes, [](const Shape* p) { return p->getStyle().width; });
    s.lineStyle = uniform(shapes, [](const Shape* p) { return p->getStyle().lineStyle; });
    s.corners = uniform(shapes, [](const Shape* p) { return p->getStyle().corners; });
    s.pathMode = uniform(shapes, [](const Shape* p) { return p->getStyle().pathMode; });
    s.startHead = uniform(shapes, [](const Shape* p) { return p->getStyle().startHead; });
    s.endHead = uniform(shapes, [](const Shape* p) { return p->getStyle().endHead; });
    s.opacity = uniform(shapes, [](const Shape* p) { return p->getStyle().opacity; });
    s.hasLabel = std::all_of(shapes.begin(), shapes.end(), [](const Shape* p) { return p->getLabel() != nullptr; });
    if (s.hasLabel) {
        s.fontSize = uniform(shapes, [](const Shape* p) { return p->getLabel()->getFontSize(); });
        s.textAlignment = uniform(
                shapes, [](const Shape* p) { return static_cast<TextAlignment::Value>(p->getLabel()->getAlign()); });
        s.textColor = uniform(shapes, [](const Shape* p) {
            Color c = p->getLabel()->getColor();
            c.alpha = 0xff;
            return c;
        });
    }
    return s;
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
