#include "BuiltinTools.h"

#include <string>  // for string

namespace xoj::canvastool {

namespace {

std::string builtinId(ToolType type) { return "xournalpp." + std::string(xoj::tool::getToolSpec(type).name); }

/// A tool of the application, which takes its fixed answers from the ToolSpec of its type
class BuiltinTool: public CanvasTool {
public:
    explicit BuiltinTool(ToolType type): CanvasTool(builtinId(type), xoj::tool::getToolSpec(type)) {}
};

/// Pen and highlighter: what they do depends on the drawing mode
class FreehandTool: public BuiltinTool {
public:
    FreehandTool(ToolType type, StrokeTool::Value kind): BuiltinTool(type), kind(kind) {}

    bool staysOnPage(DrawingType mode) const override { return xoj::tool::getDrawingTypeSpec(mode).singlePage; }
    bool takesEventsOffPage(DrawingType mode) const override {
        return xoj::tool::getDrawingTypeSpec(mode).acceptsOutOfPage;
    }
    bool isFreehand(DrawingType mode) const override {
        return mode == DRAWING_TYPE_DEFAULT || mode == DRAWING_TYPE_SHAPE_RECOGNIZER;
    }
    bool pointerFollowsButton() const override { return true; }
    bool snapsToGeometryTool() const override { return true; }
    bool altPicksColor(DrawingType mode) const override { return isFreehand(mode); }
    std::optional<StrokeTool> strokeTool() const override { return kind; }
    bool recordsAudio() const override { return kind == StrokeTool::PEN; }

private:
    StrokeTool::Value kind;
};

class EraserTool: public BuiltinTool {
public:
    EraserTool(): BuiltinTool(TOOL_ERASER) {}
    bool isFreehand(DrawingType) const override { return true; }
    bool pointerFollowsButton() const override { return true; }
    bool altPicksColor(DrawingType) const override { return false; }
    std::optional<StrokeTool> strokeTool() const override { return StrokeTool(StrokeTool::ERASER); }
};

class LaserPointerTool: public BuiltinTool {
public:
    LaserPointerTool(ToolType type, StrokeTool::Value kind): BuiltinTool(type), kind(kind) {}
    bool isFreehand(DrawingType) const override { return true; }
    bool pointerFollowsButton() const override { return true; }
    std::optional<StrokeTool> strokeTool() const override { return kind; }

private:
    StrokeTool::Value kind;
};

class HandTool: public BuiltinTool {
public:
    HandTool(): BuiltinTool(TOOL_HAND) {}
    bool pansView() const override { return true; }
    bool followsLinksOnClick() const override { return true; }
    bool pointerFollowsButton() const override { return true; }
};

class VerticalSpaceTool: public BuiltinTool {
public:
    VerticalSpaceTool(): BuiltinTool(TOOL_VERTICAL_SPACE) {}
    bool pointerFollowsButton() const override { return true; }
};

class SmartSelectTool: public BuiltinTool {
public:
    SmartSelectTool(): BuiltinTool(TOOL_SMART_SELECT) {}
    bool followsLinksOnClick() const override { return true; }
    bool altPicksColor(DrawingType) const override { return false; }
};

class ShapeTool: public BuiltinTool {
public:
    ShapeTool(): BuiltinTool(TOOL_SHAPE) {}
    /// Alt draws from the centre
    bool altPicksColor(DrawingType) const override { return false; }
};

}  // namespace

std::unique_ptr<CanvasTool> makeBuiltinTool(ToolType type) {
    switch (type) {
        case TOOL_PEN:
            return std::make_unique<FreehandTool>(type, StrokeTool::PEN);
        case TOOL_HIGHLIGHTER:
            return std::make_unique<FreehandTool>(type, StrokeTool::HIGHLIGHTER);
        case TOOL_ERASER:
            return std::make_unique<EraserTool>();
        case TOOL_LASER_POINTER_PEN:
            return std::make_unique<LaserPointerTool>(type, StrokeTool::PEN);
        case TOOL_LASER_POINTER_HIGHLIGHTER:
            return std::make_unique<LaserPointerTool>(type, StrokeTool::HIGHLIGHTER);
        case TOOL_HAND:
            return std::make_unique<HandTool>();
        case TOOL_VERTICAL_SPACE:
            return std::make_unique<VerticalSpaceTool>();
        case TOOL_SMART_SELECT:
            return std::make_unique<SmartSelectTool>();
        case TOOL_SHAPE:
            return std::make_unique<ShapeTool>();
        default:
            return std::make_unique<BuiltinTool>(type);
    }
}

}  // namespace xoj::canvastool
