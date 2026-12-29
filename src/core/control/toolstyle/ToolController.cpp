#include "ToolController.h"

#include <cstddef>  // for size_t

#include "control/Tool.h"                           // for Tool
#include "control/canvastool/CanvasTool.h"          // for CanvasTool
#include "control/canvastool/CanvasToolRegistry.h"  // for CanvasToolRegistry
#include "control/events/AppEvents.h"               // for AppEvents
#include "control/settings/ButtonConfig.h"          // for ButtonConfig
#include "control/settings/Settings.h"              // for Settings
#include "control/settings/SettingsEnums.h"         // for Button
#include "control/tools/TextEditor.h"               // for TextEditor
#include "model/Layer.h"                            // for Layer
#include "model/Text.h"                             // for Text
#include "model/XojPage.h"                          // for XojPage

#include "StyleController.h"  // for StyleController
#include "ToolUi.h"           // for ToolUi

ToolController::ToolController(ToolHandler& tools, Settings& settings, xoj::events::AppEvents& events,
                               StyleController& style, ToolUi& ui):
        toolHandler(tools), settings(settings), events(events), style(style), ui(ui) {}

void ToolController::setToolDrawingType(DrawingType type) {
    if (this->toolHandler.getDrawingType() != type) {
        ui.cancelToolInput();
        if (this->toolHandler.getDrawingType() == DRAWING_TYPE_SHAPE_RECOGNIZER) {
            ui.resetShapeRecognizers();
        }
        if (this->toolHandler.getDrawingType() == DRAWING_TYPE_SPLINE) {
            // Shape changed from spline to something else: finish ongoing splines
            ui.endSplineAllPages();
        }
        this->toolHandler.setDrawingType(type);
        if (ui.hasActions()) {
            ui.setActionState(Action::TOOL_DRAW_COORDINATE_SYSTEM, type == DRAWING_TYPE_COORDINATE_SYSTEM);
            ui.setActionState(Action::TOOL_DRAW_SPLINE, type == DRAWING_TYPE_SPLINE);
            ui.setActionState(Action::TOOL_DRAW_SHAPE_RECOGNIZER, type == DRAWING_TYPE_SHAPE_RECOGNIZER);
        }
        ui.updateToolStatus();
        ui.updateStyleBars();
    }
}

void ToolController::selectTool(ToolType type) {
    prepareToolChange(isSelectToolType(type));
    toolHandler.selectTool(type);
    toolHandler.fireToolChanged();
}

bool ToolController::selectTool(std::string_view id) {
    const auto* tool = toolHandler.getToolRegistry().find(id);
    if (!tool) {
        return false;
    }
    if (const ToolType type = tool->spec().type; type != TOOL_NONE) {
        selectTool(type);
        return true;
    }
    if (tool->spec().requiresClearedSelection) {
        ui.clearSelection();
    }
    prepareToolChange(tool->spec().isSelect);
    toolHandler.selectTool(id);
    toolHandler.fireToolChanged();
    return true;
}

void ToolController::prepareToolChange(bool toSelectTool) {
    // Picking any tool commits an open shape label: the label editor belongs to the select tool that opened it, and
    // its text element is a copy that dies with the editor (it is never a text box of the layer)
    if (auto* editor = ui.textEditor(); editor && editor->getLabelShape()) {
        ui.endTextAllPages();
    }

    // keep text-selection when switching from text to seletion tool
    auto oldTool = toolHandler.getActiveTool();
    if (oldTool && toSelectTool && oldTool->getCanvasTool().formatsNewText() && ui.textEditor() &&
        ui.textEditor()->getLabelShape() == nullptr) {
        auto* editor = ui.textEditor();
        editor->commitImContext();
        if (!editor->bufferEmpty()) {
            Text* textobj = editor->getElementAfterClosing();
            PageRef editorPage = editor->getPage();
            Layer* editorLayer = editor->getLayer();
            ui.clearSelectionEndText();

            if (editorPage) {
                bool layerValid = false;
                for (const auto* l: editorPage->getLayers()) {
                    if (l == editorLayer) {
                        layerValid = true;
                        break;
                    }
                }
                if (!layerValid) {
                    editorLayer = editorPage->getSelectedLayer();
                }

                if (editorLayer != nullptr) {
                    ui.selectElement(editorPage, editorLayer, textobj);
                }
            }
        }
    }

    ui.cancelToolInput();
}

void ToolController::selectShapeTool(ShapeToolKind kind) {
    if (requiresClearedSelection(TOOL_SHAPE)) {
        ui.clearSelection();
    }
    selectTool(TOOL_SHAPE);  // the active tool is now the toolbar's Shape tool
    if (toolHandler.getShapeKind() != kind) {
        toolHandler.setShapeKind(kind);
        updateShapeKindActions();
        ui.updateToolStatus();
    }
}

void ToolController::updateShapeKindActions() {
    const bool shapeActive = toolHandler.getToolType() == TOOL_SHAPE;
    const ShapeToolKind current = toolHandler.getShapeKind();
    for (size_t i = 0; i < SHAPE_TOOL_KIND_COUNT; ++i) {
        const auto& spec = getShapeToolKindSpec(static_cast<ShapeToolKind>(i));
        ui.setActionEnabled(spec.action, true);
        ui.setActionState(spec.action, shapeActive && spec.kind == current);
    }
}

void ToolController::selectDefaultTool() {
    ButtonConfig* cfg = settings.getButtonConfig(Button::BUTTON_DEFAULT);
    cfg->applyConfigToToolbarTool(&toolHandler);

    selectTool(std::string_view(toolHandler.activeCanvasTool().id()));
}

void ToolController::toolRemoved(const xoj::canvastool::CanvasTool& tool, bool inUse) {
    ui.dropGesturesOf(tool);
    if (inUse) {
        ui.cancelToolInput();
    }
}

void ToolController::toolChanged() {
    this->events.note(xoj::events::Event::TOOL);
    if (!ui.hasActions()) {
        return;  // While the program starts; initWindow() selects the tool again
    }
    ToolType type = toolHandler.getToolType();

    ui.setActionState(Action::SELECT_TOOL, type);

    // The pen/highlighter drawing modes
    ui.setActionEnabled(Action::TOOL_DRAW_COORDINATE_SYSTEM, toolHandler.hasCapability(TOOL_CAP_COORDINATE_SYSTEM));
    ui.setActionEnabled(Action::TOOL_DRAW_SPLINE, toolHandler.hasCapability(TOOL_CAP_SPLINE));
    ui.setActionEnabled(Action::TOOL_DRAW_SHAPE_RECOGNIZER, toolHandler.hasCapability(TOOL_CAP_RECOGNIZER));

    DrawingType dt = toolHandler.getDrawingType();
    ui.setActionState(Action::TOOL_DRAW_COORDINATE_SYSTEM, dt == DRAWING_TYPE_COORDINATE_SYSTEM);
    ui.setActionState(Action::TOOL_DRAW_SPLINE, dt == DRAWING_TYPE_SPLINE);
    ui.setActionState(Action::TOOL_DRAW_SHAPE_RECOGNIZER, dt == DRAWING_TYPE_SHAPE_RECOGNIZER);

    // The shape kinds select the Shape tool: always enabled, checked for the kind of an active Shape tool
    updateShapeKindActions();

    bool enableSize = toolHandler.hasCapability(TOOL_CAP_SIZE);
    ui.setActionEnabled(Action::TOOL_SIZE, enableSize);
    if (enableSize) {
        style.toolSizeChanged();
    }

    // Set or reset the lineStyle
    style.toolLineStyleChanged();

    bool enableFill = toolHandler.hasCapability(TOOL_CAP_FILL);
    ui.setActionEnabled(Action::TOOL_FILL, enableFill);
    ui.setActionEnabled(Action::TOOL_FILL_OPACITY, toolHandler.getFillOpacityFeature() != OPACITY_NONE);
    if (enableFill) {
        style.toolFillChanged();
    }

    bool enableColor = toolHandler.hasCapability(TOOL_CAP_COLOR);
    ui.setActionEnabled(Action::TOOL_COLOR, enableColor);
    ui.setActionEnabled(Action::SELECT_COLOR, enableColor);
    if (enableColor) {
        style.toolColorChanged();
    }

    bool enableTextAlign = toolHandler.hasCapability(TOOL_CAP_ALIGN);
    ui.setActionEnabled(Action::TEXT_ALIGNMENT, enableTextAlign);
    if (enableTextAlign) {
        ui.setActionState(Action::TEXT_ALIGNMENT, toolHandler.getActiveTool()->getTextAlignment());
    }
    bool enableTextJustify = toolHandler.hasCapability(TOOL_CAP_JUSTIFY);
    ui.setActionEnabled(Action::TEXT_JUSTIFY, enableTextJustify);
    if (enableTextJustify) {
        ui.setActionState(Action::TEXT_JUSTIFY, toolHandler.getActiveTool()->getTextJustify());
    }

    const bool enableTextFormatting = toolHandler.activeCanvasTool().formatsNewText();
    for (auto action: {Action::TEXT_BOLD, Action::TEXT_ITALIC, Action::TEXT_UNDERLINE, Action::TEXT_STRIKETHROUGH,
                       Action::TEXT_SUPERSCRIPT, Action::TEXT_SUBSCRIPT}) {
        ui.setActionEnabled(action, enableTextFormatting);
        if (!enableTextFormatting) {
            ui.setActionState(action, false);
        }
    }
    if (!ui.textEditor()) {
        ui.setActionEnabled(Action::TEXT_HIGHLIGHT, false);
    }
    if (enableTextFormatting) {
        if (auto* editor = ui.textEditor(); editor) {
            editor->updateFormattingActions();
        } else {
            // Idle Text tool: the toggles are the formatting of the next new text box
            style.syncTextDefaultActions();
        }
    }

    ui.updateCursor();

    // A shape label editor ends with any tool change, even to the Text tool (see selectTool)
    if (auto* editor = ui.textEditor(); !enableTextFormatting || (editor && editor->getLabelShape())) {
        ui.endTextAllPages();
    }
    if (toolHandler.activeCanvasTool().hoverFeedback(toolHandler) != xoj::canvastool::HoverFeedback::LINK_ELEMENT) {
        ui.endLinkAllPages();
    }
    if (toolHandler.getDrawingType() != DRAWING_TYPE_SPLINE) {
        ui.endSplineAllPages();
    }
    if (toolHandler.getDrawingType() != DRAWING_TYPE_SHAPE_RECOGNIZER) {
        ui.resetShapeRecognizers();
    }
    ui.updateToolStatus();
    ui.updateStyleBars();
}
