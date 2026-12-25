#include "Tool.h"

#include <optional>
#include <utility>

#include "control/canvastool/CanvasTool.h"

Tool::Tool(const xoj::canvastool::CanvasTool& canvasTool):
        canvasTool{&canvasTool},
        name{canvasTool.spec().name},
        type{canvasTool.spec().type},
        thickness{canvasTool.spec().defaultThickness},
        capabilities{static_cast<ToolCapabilities>(canvasTool.spec().capabilities)} {
    setColor(canvasTool.spec().defaultColor);
}

Tool::Tool(const Tool& t):
        canvasTool{t.canvasTool},
        name{t.name},
        type{t.type},
        thickness{t.thickness},
        capabilities{t.capabilities},
        shapeKind{t.shapeKind},
        shapeCorners{t.shapeCorners},
        shapeFillColor{t.shapeFillColor},
        shapeHeadStyle{t.shapeHeadStyle},
        shapeOpacity{t.shapeOpacity},
        shapePathMode{t.shapePathMode},
        textHighlightColor{t.textHighlightColor},
        textDefaultBold{t.textDefaultBold},
        textDefaultItalic{t.textDefaultItalic},
        textDefaultAttributes{t.textDefaultAttributes} {
    setColor(t.getColor());
}

Tool::~Tool() {}

auto Tool::getName() const -> std::string { return this->name; }

auto Tool::getToolType() const -> ToolType { return this->type; }

void Tool::setCapability(ToolCapabilities capability, bool enabled) {
    if (enabled) {
        this->capabilities = static_cast<ToolCapabilities>(this->capabilities | capability);
    } else {
        this->capabilities = static_cast<ToolCapabilities>(this->capabilities & ~capability);
    }
}

auto Tool::hasCapability(ToolCapabilities cap) const -> bool { return (this->capabilities & cap) != 0; }

auto Tool::getThickness(ToolSize size) const -> double { return this->thickness.value()[size - TOOL_SIZE_VERY_FINE]; }

auto Tool::isDrawingTool() const -> bool { return this->canvasTool->spec().isDrawing; }
