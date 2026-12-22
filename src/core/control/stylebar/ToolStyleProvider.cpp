#include "ToolStyleProvider.h"

#include <algorithm>  // for clamp
#include <array>      // for array
#include <cstdint>    // for uint32_t, uint8_t
#include <optional>   // for optional

#include "control/Control.h"                 // for Control
#include "control/ShapeToolKind.h"           // for getShapeToolKindSpec
#include "control/Tool.h"                    // for Tool
#include "control/ToolEnums.h"               // for ToolType, TOOL_SHAPE, TOOL_PEN, ...
#include "control/ToolHandler.h"             // for ToolHandler
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/settings/Settings.h"       // for Settings
#include "model/Font.h"                      // for XojFont
#include "model/ShapeTypes.h"                // for isClosedKind, ArrowHead
#include "model/Text.h"                      // for Text
#include "model/TextAlignment.h"             // for TextAlignment

namespace xoj::stylebar {

namespace {

bool isStyledTool(ToolType type) {
    return type == TOOL_SHAPE || type == TOOL_PEN || type == TOOL_HIGHLIGHTER || type == TOOL_ERASER ||
           type == TOOL_TEXT || type == TOOL_LATEX;
}

std::array<double, Tool::toolSizes> thicknessTableOf(const Tool& tool) {
    std::array<double, Tool::toolSizes> table{};
    if (tool.hasCapability(TOOL_CAP_SIZE)) {
        for (int i = 0; i < Tool::toolSizes; ++i) {
            table[static_cast<size_t>(i)] = tool.getThickness(static_cast<ToolSize>(i));
        }
    }
    return table;
}

std::optional<ToolSize> resolveToolSize(const StyleEdit& edit, const Tool& tool) {
    if (edit.toolSize) {
        return *edit.toolSize;
    }
    if (edit.width && tool.hasCapability(TOOL_CAP_SIZE)) {
        return matchToolSize(*edit.width, thicknessTableOf(tool));
    }
    return std::nullopt;
}

DrawingType normalizeDrawingMode(DrawingType dt) {
    switch (dt) {
        case DRAWING_TYPE_COORDINATE_SYSTEM:
        case DRAWING_TYPE_SPLINE:
        case DRAWING_TYPE_SHAPE_RECOGNIZER:
            return dt;
        default:
            return DRAWING_TYPE_DEFAULT;
    }
}

}  // namespace

ToolStyleProvider::ToolStyleProvider(Control* control): control(control) {}

bool ToolStyleProvider::isActive() const {
    const ToolHandler* tools = control ? control->getToolHandler() : nullptr;
    // The tool selected in the toolbar, not the active one: a middle-drag pan, the stylus eraser tip or a drag in the
    // margin switch the active tool for the length of a gesture, and the bar must stay where it is
    return tools && isStyledTool(tools->getToolbarToolType());
}

StyleBarState ToolStyleProvider::state() const {
    ToolHandler* tools = control ? control->getToolHandler() : nullptr;
    if (!tools) {
        return StyleBarState{};
    }
    const ToolType type = tools->getToolbarToolType();
    if (!isStyledTool(type)) {
        return StyleBarState{};
    }

    StyleBarState s;
    s.kind = ContextKind::Tool;
    s.targetKey = static_cast<size_t>(type) + 1;
    s.count = 1;

    switch (type) {
        case TOOL_SHAPE: {
            const Tool& tool = tools->getTool(TOOL_SHAPE);
            const ShapeToolKindSpec& kind = getShapeToolKindSpec(tools->getToolbarShapeKind());
            const ShapeStyle style = tools->toolbarShapeStyle();

            s.hasShapes = true;
            s.shapeCount = 1;
            s.allClosed = isClosedKind(kind.shape);
            s.allCornered = kind.shape == ShapeKind::Rectangle || kind.shape == ShapeKind::Diamond;
            s.allLinear = !isClosedKind(kind.shape);
            // Only the arrow kinds have a head to choose: a plain Line shows Path without Heads
            s.showHeads = kind.start != ArrowHead::None || kind.end != ArrowHead::None;

            s.showStroke = true;
            if (s.allClosed) {
                s.fillMode = FillMode::ShapeColor;
            }
            s.showWidth = true;
            s.showLineStyle = true;
            s.showOpacity = true;

            s.color = tool.getColor();
            s.color->alpha = 0xff;
            s.fill = style.fill;
            s.widthTable = thicknessTableOf(tool);
            s.width = style.width;
            s.toolSize = matchToolSize(style.width, *s.widthTable);
            s.lineStyle = style.lineStyle;
            s.corners = style.corners;
            s.pathMode = style.pathMode;
            s.startHead = style.startHead;
            s.endHead = style.endHead;
            s.toolHeadStyle = tools->getToolbarShapeHeadStyle();
            s.opacity = style.opacity;
            s.toolFillAlpha = static_cast<uint8_t>(std::clamp(tool.getFillAlpha(), 0, 255));
            break;
        }
        case TOOL_PEN: {
            const Tool& tool = tools->getTool(TOOL_PEN);
            s.showStroke = true;
            s.fillMode = FillMode::StrokeToggle;
            s.showWidth = true;
            s.showLineStyle = true;
            s.showDrawingMode = true;

            s.color = tool.getColor();
            s.color->alpha = 0xff;
            s.strokeFilled = tool.getFill();
            s.strokeFillAlpha = static_cast<uint8_t>(std::clamp(tool.getFillAlpha(), 0, 255));
            s.widthTable = thicknessTableOf(tool);
            s.toolSize = tool.getSize();
            s.width = tool.getThickness(tool.getSize());
            s.lineStyle = tool.getLineStyle();
            s.drawingType = normalizeDrawingMode(tool.getDrawingType());
            break;
        }
        case TOOL_HIGHLIGHTER: {
            const Tool& tool = tools->getTool(TOOL_HIGHLIGHTER);
            s.showStroke = true;
            s.fillMode = FillMode::StrokeToggle;
            s.showWidth = true;
            s.showDrawingMode = true;

            s.color = tool.getColor();
            s.color->alpha = 0xff;
            s.strokeFilled = tool.getFill();
            s.strokeFillAlpha = static_cast<uint8_t>(std::clamp(tool.getFillAlpha(), 0, 255));
            s.widthTable = thicknessTableOf(tool);
            s.toolSize = tool.getSize();
            s.width = tool.getThickness(tool.getSize());
            s.drawingType = normalizeDrawingMode(tool.getDrawingType());
            break;
        }
        case TOOL_ERASER: {
            const Tool& tool = tools->getTool(TOOL_ERASER);
            s.showEraserMode = true;
            s.showWidth = true;

            s.eraserType = tool.getEraserType();
            s.widthTable = thicknessTableOf(tool);
            s.toolSize = tool.getSize();
            s.width = tool.getThickness(tool.getSize());
            break;
        }
        case TOOL_TEXT: {
            const Tool& tool = tools->getTool(TOOL_TEXT);
            const XojFont font = control->getSettings()->getFont();
            const uint32_t attrs = tools->getTextDefaultAttributes();

            s.showFont = true;
            s.showFontFamily = true;
            s.showTextStyle = true;
            s.showTextColor = true;
            s.showTextAlign = true;
            s.showTextJustify = true;

            s.fontFamily = Text::familyOf(font);
            s.fontSize = font.getSize();
            s.textBold = tools->getTextDefaultBold();
            s.textItalic = tools->getTextDefaultItalic();
            s.textUnderline = (attrs & Text::UNDERLINE) != 0;
            s.textStrikethrough = (attrs & Text::STRIKETHROUGH) != 0;
            s.textSuperscript = (attrs & Text::SUPERSCRIPT) != 0;
            s.textSubscript = (attrs & Text::SUBSCRIPT) != 0;
            s.textColor = tool.getColor();
            s.textColor->alpha = 0xff;
            s.textAlignment = static_cast<TextAlignment::Value>(tool.getTextAlignment());
            s.textJustify = tool.getTextJustify();
            break;
        }
        case TOOL_LATEX: {
            const Tool& tool = tools->getTool(TOOL_LATEX);
            s.showStroke = true;
            s.colorOnlyLabel = true;
            s.color = tool.getColor();
            s.color->alpha = 0xff;
            break;
        }
        default:
            return StyleBarState{};
    }

    finalizeGroups(s);
    return s;
}

void ToolStyleProvider::apply(const StyleEdit& edit) {
    ToolHandler* tools = control ? control->getToolHandler() : nullptr;
    if (!tools) {
        return;
    }
    const ToolType type = tools->getToolbarToolType();
    if (!isStyledTool(type)) {
        return;
    }

    switch (type) {
        case TOOL_SHAPE: {
            StyleEdit shapeEdit = edit;
            if (!shapeEdit.width && shapeEdit.toolSize) {
                shapeEdit.width = tools->getTool(TOOL_SHAPE).getThickness(*shapeEdit.toolSize);
            }
            tools->applyShapeStyleEdit(shapeEdit);
            break;
        }
        case TOOL_PEN: {
            Tool& tool = tools->getTool(TOOL_PEN);
            if (edit.color) {
                Color color = *edit.color;
                color.alpha = tool.getColor().alpha;
                tool.setColor(color);
                control->toolColorChanged();
            }
            if (edit.strokeFill) {
                tools->setPenFillEnabled(*edit.strokeFill);
            }
            if (edit.strokeFillAlpha) {
                tools->setPenFill(static_cast<int>(*edit.strokeFillAlpha));
                control->toolFillChanged();
            }
            if (auto size = resolveToolSize(edit, tool)) {
                tool.setSize(*size);
                control->toolSizeChanged();
            }
            if (edit.lineStyle) {
                tool.setLineStyle(*edit.lineStyle);
                control->toolLineStyleChanged();
            }
            if (edit.drawingType) {
                control->setToolDrawingType(normalizeDrawingMode(*edit.drawingType));
            }
            break;
        }
        case TOOL_HIGHLIGHTER: {
            Tool& tool = tools->getTool(TOOL_HIGHLIGHTER);
            if (edit.color) {
                Color color = *edit.color;
                color.alpha = tool.getColor().alpha;
                tool.setColor(color);
                control->toolColorChanged();
            }
            if (edit.strokeFill) {
                tools->setHighlighterFillEnabled(*edit.strokeFill);
            }
            if (edit.strokeFillAlpha) {
                tools->setHighlighterFill(static_cast<int>(*edit.strokeFillAlpha));
                control->toolFillChanged();
            }
            if (auto size = resolveToolSize(edit, tool)) {
                tool.setSize(*size);
                control->toolSizeChanged();
            }
            if (edit.drawingType) {
                control->setToolDrawingType(normalizeDrawingMode(*edit.drawingType));
            }
            break;
        }
        case TOOL_ERASER: {
            Tool& tool = tools->getTool(TOOL_ERASER);
            if (edit.eraserType) {
                tools->setEraserType(*edit.eraserType);
            }
            if (auto size = resolveToolSize(edit, tool)) {
                tool.setSize(*size);
                control->toolSizeChanged();
            }
            break;
        }
        case TOOL_TEXT: {
            Tool& tool = tools->getTool(TOOL_TEXT);
            if (edit.font) {
                control->fontChanged(*edit.font);
            } else if (edit.fontFamily || edit.fontSize || edit.fontSizeDelta) {
                XojFont font = control->getSettings()->getFont();
                if (edit.fontFamily && !edit.fontFamily->empty()) {
                    font = Text::withFamily(font, *edit.fontFamily);
                }
                if (edit.fontSize && *edit.fontSize > 0) {
                    font = Text::withSize(font, *edit.fontSize);
                }
                if (edit.fontSizeDelta) {
                    font = Text::withSize(font, std::max(1.0, font.getSize() + *edit.fontSizeDelta));
                }
                control->fontChanged(font);
            }

            bool defaultsChanged = false;
            if (edit.bold) {
                tools->setTextDefaultBold(*edit.bold);
                defaultsChanged = true;
            }
            if (edit.italic) {
                tools->setTextDefaultItalic(*edit.italic);
                defaultsChanged = true;
            }
            if (edit.underline) {
                tools->setTextDefaultAttribute(Text::UNDERLINE, *edit.underline);
                defaultsChanged = true;
            }
            if (edit.strikethrough) {
                tools->setTextDefaultAttribute(Text::STRIKETHROUGH, *edit.strikethrough);
                defaultsChanged = true;
            }
            // Apply disabling script edits before enabling ones (mutual exclusion)
            if (edit.superscript && !*edit.superscript) {
                tools->setTextDefaultAttribute(Text::SUPERSCRIPT, false);
                defaultsChanged = true;
            }
            if (edit.subscript && !*edit.subscript) {
                tools->setTextDefaultAttribute(Text::SUBSCRIPT, false);
                defaultsChanged = true;
            }
            if (edit.superscript && *edit.superscript) {
                tools->setTextDefaultAttribute(Text::SUPERSCRIPT, true);
                defaultsChanged = true;
            }
            if (edit.subscript && *edit.subscript) {
                tools->setTextDefaultAttribute(Text::SUBSCRIPT, true);
                defaultsChanged = true;
            }
            if (defaultsChanged) {
                control->syncTextDefaultActions();
            }

            if (edit.textColor) {
                Color color = *edit.textColor;
                color.alpha = 0xff;
                tool.setColor(color);
                control->toolColorChanged();
            }
            if (edit.textAlignment) {
                tools->setTextAlignment(*edit.textAlignment);
                if (auto* db = control->getActionDatabase()) {
                    db->setActionState(Action::TEXT_ALIGNMENT, *edit.textAlignment);
                }
            }
            if (edit.textJustify) {
                tools->setTextJustify(*edit.textJustify);
                if (auto* db = control->getActionDatabase()) {
                    db->setActionState(Action::TEXT_JUSTIFY, *edit.textJustify);
                }
            }
            break;
        }
        case TOOL_LATEX: {
            if (edit.color) {
                Tool& tool = tools->getTool(TOOL_LATEX);
                Color color = *edit.color;
                color.alpha = 0xff;
                tool.setColor(color);
                control->toolColorChanged();
            }
            break;
        }
        default:
            break;
    }
}

}  // namespace xoj::stylebar
