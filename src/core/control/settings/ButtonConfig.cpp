#include "ButtonConfig.h"

#include <utility>  // for move

#include "control/Tool.h"         // for Tool
#include "control/ToolHandler.h"  // for ToolHandler

ButtonConfig::ButtonConfig(ToolType action, std::optional<Color> color, ToolSize size, DrawingType drawingType,
                           EraserType eraserMode, StrokeType strokeType):
        toolId(xoj::tool::builtinToolId(action)),
        color(color),
        size(size),
        eraserMode(eraserMode),
        drawingType(drawingType),
        strokeType(strokeType),
        disableDrawing(false) {}

ButtonConfig::~ButtonConfig() = default;

auto ButtonConfig::getDisableDrawing() const -> bool { return this->disableDrawing; }

void ButtonConfig::setDisableDrawing(bool disable) { this->disableDrawing = disable; }

auto ButtonConfig::getDrawingType() const -> DrawingType { return this->drawingType; }

auto ButtonConfig::getShapeKind() const -> std::optional<ShapeToolKind> { return this->shapeKind; }

auto ButtonConfig::getAction() const -> ToolType { return xoj::tool::builtinToolType(this->toolId); }

auto ButtonConfig::getToolId() const -> const std::string& { return this->toolId; }

void ButtonConfig::setTool(std::string id, std::string name) {
    this->toolId = std::move(id);
    this->toolName = std::move(name);
}

void ButtonConfig::initButton(ToolHandler* toolHandler, Button button) const {
    toolHandler->resetButtonTool(std::string_view(this->toolId), button);

    const Tool* found = toolHandler->findTool(this->toolId);
    if (!found) {
        return;  // no tool, or one which is not there
    }
    const Tool& t = *found;
    const ToolType action = getAction();

    if (t.hasCapability(TOOL_CAP_SIZE) && this->size != TOOL_SIZE_NONE) {
        toolHandler->setButtonSize(this->size, button);
    }
    if (t.hasCapability(TOOL_CAP_COLOR) && this->color) {
        toolHandler->setButtonColor(*this->color, button);
    }
    if (t.hasCapability(TOOL_CAP_LINE_STYLE) && this->strokeType != STROKE_TYPE_NONE) {
        toolHandler->setButtonStrokeType(this->strokeType, button);
    }

    // No TOOL_CAP_BLA for that
    if ((action == TOOL_PEN || action == TOOL_HIGHLIGHTER) && this->drawingType != DRAWING_TYPE_DONT_CHANGE) {
        toolHandler->setButtonDrawingType(this->drawingType, button);
    }
    if (action == TOOL_ERASER && this->eraserMode != ERASER_TYPE_NONE) {
        toolHandler->setButtonEraserType(this->eraserMode, button);
    }
}

void ButtonConfig::applyConfigToToolbarTool(ToolHandler* toolHandler) const {
    if (!toolHandler->selectTool(std::string_view(this->toolId))) {
        return;
    }
    const Tool* t = toolHandler->getActiveTool();
    const ToolType action = getAction();

    if (action == TOOL_SHAPE && this->shapeKind) {
        toolHandler->setShapeKind(*this->shapeKind);
    }

    if (t->hasCapability(TOOL_CAP_SIZE) && this->size != TOOL_SIZE_NONE) {
        toolHandler->setSize(this->size);
    }
    if (t->hasCapability(TOOL_CAP_COLOR) && this->color) {
        toolHandler->setColor(*this->color, false);
    }
    if (t->hasCapability(TOOL_CAP_LINE_STYLE) && this->strokeType != STROKE_TYPE_NONE) {
        toolHandler->setLineStyle(strokeTypeToLineStyle(this->strokeType));
    }

    // No TOOL_CAP_BLA for that
    if ((action == TOOL_PEN || action == TOOL_HIGHLIGHTER) && this->drawingType != DRAWING_TYPE_DONT_CHANGE) {
        toolHandler->setDrawingType(this->drawingType);
    }
    if (action == TOOL_ERASER && this->eraserMode != ERASER_TYPE_NONE) {
        toolHandler->setEraserType(this->eraserMode);
    }
}

auto ButtonConfig::applyNoChangeSettings(ToolHandler* toolHandler, Button button) const -> bool {
    const Tool* found = toolHandler->findTool(this->toolId);
    if (!found) {
        return false;
    }
    const Tool& t = *found;
    const ToolType action = getAction();

    if (t.hasCapability(TOOL_CAP_SIZE) && this->size == TOOL_SIZE_NONE) {
        toolHandler->setButtonSize(t.getSize(), button);
    }
    if (t.hasCapability(TOOL_CAP_COLOR) && !this->color) {
        toolHandler->setButtonColor(t.getColor(), button);
    }
    if (t.hasCapability(TOOL_CAP_LINE_STYLE) && this->strokeType == STROKE_TYPE_NONE) {
        toolHandler->setButtonStrokeType(t.getLineStyle(), button);
    }

    // No TOOL_CAP_BLA for that
    if ((action == TOOL_PEN || action == TOOL_HIGHLIGHTER) && this->drawingType == DRAWING_TYPE_DONT_CHANGE) {
        toolHandler->setButtonDrawingType(t.getDrawingType(), button);
    }
    if (action == TOOL_ERASER && this->eraserMode == ERASER_TYPE_NONE) {
        toolHandler->setButtonEraserType(t.getEraserType(), button);
    }
    if (action == TOOL_SHAPE) {
        // Corners and fill come from the toolbar's Shape tool; so does the kind, unless the button sets its own
        toolHandler->setButtonShapeSettings(button, this->shapeKind);
    }

    return true;
}
