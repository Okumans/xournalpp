#include "BuiltinTools.h"

#include <string>   // for string
#include <utility>  // for pair

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/stylebar/ToolStyle.h"
#include "control/tools/CoordinateSystemHandler.h"
#include "control/tools/EraseGesture.h"
#include "control/tools/ImageSizeSelection.h"
#include "control/tools/LaserPointerHandler.h"
#include "control/tools/LatexGesture.h"
#include "control/tools/LinkGesture.h"
#include "control/tools/PdfTextGesture.h"
#include "control/tools/PlayObjectGesture.h"
#include "control/tools/SelectAreaGesture.h"
#include "control/tools/SelectObjectGesture.h"
#include "control/tools/ShapeToolHandler.h"
#include "control/tools/SmartSelectGesture.h"
#include "control/tools/SplineHandler.h"
#include "control/tools/StrokeHandler.h"
#include "control/tools/TextGesture.h"
#include "control/tools/VerticalToolHandler.h"
#include "gui/PageView.h"
#include "util/i18n.h"

namespace xoj::canvastool {

namespace {

/// The tools a button can be set to, in the order of its preferences, with their icons
constexpr std::pair<ToolType, const char*> ON_BUTTONS[] = {
        {TOOL_PEN, "tool-pencil"},
        {TOOL_ERASER, "tool-eraser"},
        {TOOL_HIGHLIGHTER, "tool-highlighter"},
        {TOOL_TEXT, "tool-text"},
        {TOOL_LATEX, "tool-math-tex"},
        {TOOL_LINK, "tool-link"},
        {TOOL_SHAPE, "draw-rect"},
        {TOOL_IMAGE, "tool-image"},
        {TOOL_LASER_POINTER_PEN, "laser-pointer"},
        {TOOL_LASER_POINTER_HIGHLIGHTER, "laser-pointer"},
        {TOOL_VERTICAL_SPACE, "vertical-space"},
        {TOOL_SELECT_REGION, "select-lasso"},
        {TOOL_SELECT_RECT, "select-rect"},
        {TOOL_SELECT_MULTILAYER_REGION, "select-multilayer-lasso"},
        {TOOL_SELECT_MULTILAYER_RECT, "select-multilayer-rect"},
        {TOOL_SELECT_OBJECT, "object-select"},
        {TOOL_PLAY_OBJECT, "object-play"},
        {TOOL_HAND, "hand"},
        {TOOL_SELECT_PDF_TEXT_LINEAR, "select-pdf-text-ht"},
        {TOOL_SELECT_PDF_TEXT_RECT, "select-pdf-text-area"},
        {TOOL_SMART_SELECT, "combo-selection"},
};

/// A tool of the application, which takes its fixed answers from the ToolSpec of its type
class BuiltinTool: public CanvasTool {
public:
    explicit BuiltinTool(ToolType type, AVAILABLECURSORS pointer = CRSR_TCROSS):
            CanvasTool(xoj::tool::builtinToolId(type), xoj::tool::getToolSpec(type)), pointer(pointer) {}

    ToolCursor cursor(const CursorState&) const override { return pointer; }
    ToolPresentation presentation() const override {
        ToolPresentation shown;
        shown.buttonPlace = std::nullopt;
        for (size_t i = 0; i < std::size(ON_BUTTONS); ++i) {
            if (ON_BUTTONS[i].first == spec().type) {
                shown.icon = ON_BUTTONS[i].second;
                shown.buttonPlace = static_cast<int>(i);
            }
        }
        return shown;
    }

private:
    AVAILABLECURSORS pointer;
};

ToolCursor drawnCursorOf(StrokeTool::Value kind) {
    return kind == StrokeTool::HIGHLIGHTER ? ToolCursor::Drawn::HIGHLIGHTER : ToolCursor::Drawn::PEN;
}

std::unique_ptr<InputHandler> makeStrokeGesture(const GestureContext& c) {
    return std::make_unique<StrokeHandler>(&c.control, c.page, c.view.getStraightLineConstraint(),
                                           c.view.getShapeRecognizer());
}

/// Pen and highlighter: what they do depends on the drawing mode
class FreehandTool: public BuiltinTool {
public:
    FreehandTool(ToolType type, StrokeTool::Value kind): BuiltinTool(type), kind(kind) {}

    OpacityFeature fillOpacity() const override {
        return kind == StrokeTool::HIGHLIGHTER ? OPACITY_FILL_HIGHLIGHTER : OPACITY_FILL_PEN;
    }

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
    const xoj::stylebar::ToolStyle* style() const override {
        return kind == StrokeTool::PEN ? &xoj::stylebar::penStyle() : &xoj::stylebar::highlighterStyle();
    }
    ToolCursor cursor(const CursorState&) const override { return drawnCursorOf(kind); }
    /// A drawing mode is what the user knows it by: "Spline", not "Pen"
    const char* currentName(const ToolHandler& tools) const override {
        const DrawingType mode = tools.getDrawingType();
        return mode >= DRAWING_TYPE_LINE ? _(xoj::tool::getDrawingTypeSpec(mode).displayName) :
                                           BuiltinTool::currentName(tools);
    }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        switch (c.control.getToolHandler()->getDrawingType()) {
            case DRAWING_TYPE_SPLINE:
                return std::make_unique<SplineHandler>(&c.control, c.page);
            case DRAWING_TYPE_COORDINATE_SYSTEM:
                return std::make_unique<CoordinateSystemHandler>(&c.control, c.page);
            default:
                return makeStrokeGesture(c);
        }
    }
    /// One spline: the pen's takes the highlighter's points, and the other way around
    const void* gestureFamily() const override {
        static constexpr char FREEHAND_FAMILY = 0;
        return &FREEHAND_FAMILY;
    }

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
    ToolCursor cursor(const CursorState&) const override { return ToolCursor::Drawn::ERASER; }
    const xoj::stylebar::ToolStyle* style() const override { return &xoj::stylebar::eraserStyle(); }
    /// Whiteout paints over, the other modes take away
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        if (c.control.getToolHandler()->getEraserType() == ERASER_TYPE_WHITEOUT) {
            return makeStrokeGesture(c);
        }
        return std::make_unique<EraseGesture>(&c.control, c.page, &c.view, *this);
    }
    HoverFeedback hoverFeedback(const ToolHandler& tools) const override {
        return tools.getEraserType() == ERASER_TYPE_DELETE_STROKE ? HoverFeedback::ERASE_TARGET : HoverFeedback::NONE;
    }
};

class LaserPointerTool: public BuiltinTool {
public:
    LaserPointerTool(ToolType type, StrokeTool::Value kind): BuiltinTool(type), kind(kind) {}
    ToolCursor cursor(const CursorState&) const override { return drawnCursorOf(kind); }
    bool isFreehand(DrawingType) const override { return true; }
    bool pointerFollowsButton() const override { return true; }
    std::optional<StrokeTool> strokeTool() const override { return kind; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<LaserPointerHandler>(&c.view, &c.control, c.page);
    }
    /// One trail per page: either laser continues the other's
    const void* gestureFamily() const override {
        static constexpr char LASER_FAMILY = 0;
        return &LASER_FAMILY;
    }

private:
    StrokeTool::Value kind;
};

class HandTool: public BuiltinTool {
public:
    HandTool(): BuiltinTool(TOOL_HAND, CRSR_GRAB) {}
    bool pansView() const override { return true; }
    LinkClicks linkClicks() const override { return LinkClicks::ALWAYS; }
    bool pointerFollowsButton() const override { return true; }
};

class VerticalSpaceTool: public BuiltinTool {
public:
    VerticalSpaceTool(): BuiltinTool(TOOL_VERTICAL_SPACE, CRSR_SB_V_DOUBLE_ARROW) {}
    bool pointerFollowsButton() const override { return true; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<VerticalToolHandler>(&c.control, c.page);
    }
};

class SelectAreaTool: public BuiltinTool {
public:
    using Outline = SelectAreaGesture::Outline;
    using Layers = SelectAreaGesture::Layers;

    SelectAreaTool(ToolType type, Outline outline, Layers layers):
            BuiltinTool(type), outline(outline), layers(layers) {}
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<SelectAreaGesture>(&c.control, c.page, c.view, outline, layers);
    }

private:
    Outline outline;
    Layers layers;
};

class SelectObjectTool: public BuiltinTool {
public:
    SelectObjectTool(): BuiltinTool(TOOL_SELECT_OBJECT, CRSR_DEFAULT) {}
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<SelectObjectGesture>(&c.control, c.page, c.view);
    }
};

class SmartSelectTool: public BuiltinTool {
public:
    SmartSelectTool(): BuiltinTool(TOOL_SMART_SELECT) {}
    OpacityFeature fillOpacity() const override { return OPACITY_SELECT_PDF_TEXT_MARKER; }
    /// Shift can mean a move, a box or text: that is known only when the pointer has moved
    SelectionAtPress selectionAtPress(const HeldKeys&) const override { return SelectionAtPress::STAYS; }
    bool shiftClickInSelectionAdds() const override { return true; }
    LinkClicks linkClicks() const override { return LinkClicks::BESIDE_ELEMENTS; }
    bool editsText() const override { return true; }
    bool showsSelectionBar() const override { return true; }
    bool altPicksColor(DrawingType) const override { return false; }
    ToolCursor cursor(const CursorState& state) const override {
        return state.overSmartSelectText ? CRSR_XTERM : CRSR_DEFAULT;
    }
    HoverFeedback hoverFeedback(const ToolHandler&) const override { return HoverFeedback::PICK_TARGET; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<SmartSelectGesture>(&c.control, c.page, c.view);
    }
};

class PdfTextTool: public BuiltinTool {
public:
    PdfTextTool(ToolType type, XojPdfPageSelectionStyle style, AVAILABLECURSORS pointer):
            BuiltinTool(type, pointer), selectionStyle(style) {}
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<PdfTextGesture>(&c.control, c.page, c.view, selectionStyle);
    }

private:
    XojPdfPageSelectionStyle selectionStyle;
};

class TextTool: public BuiltinTool {
public:
    TextTool(): BuiltinTool(TOOL_TEXT) {}
    const xoj::stylebar::ToolStyle* style() const override { return &xoj::stylebar::textStyle(); }
    ToolCursor cursor(const CursorState& state) const override { return state.hidden ? CRSR_BLANK_CURSOR : CRSR_XTERM; }
    bool editsText() const override { return true; }
    bool formatsNewText() const override { return true; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<TextGesture>(&c.control, c.page, c.view);
    }
};

class LinkTool: public BuiltinTool {
public:
    LinkTool(): BuiltinTool(TOOL_LINK) {}
    ToolCursor cursor(const CursorState& state) const override { return state.overLink ? CRSR_ALIAS : CRSR_HAND2; }
    LinkClicks linkClicks() const override { return LinkClicks::NEVER; }
    HoverFeedback hoverFeedback(const ToolHandler&) const override { return HoverFeedback::LINK_ELEMENT; }
    /// The popover of a link, with its button to edit it, closes when another tool is chosen
    bool staysAfterButton() const override { return true; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<LinkGesture>(&c.control, c.page, c.view);
    }
};

class ImageTool: public BuiltinTool {
public:
    ImageTool(): BuiltinTool(TOOL_IMAGE, CRSR_TCROSS) {}
    bool tracksPressedInput() const override { return false; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<ImageSizeSelection>(&c.control, c.page);
    }
};

class PlayObjectTool: public BuiltinTool {
public:
    PlayObjectTool(): BuiltinTool(TOOL_PLAY_OBJECT, CRSR_HAND2) {}
    bool fadesSilentElements() const override { return true; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<PlayObjectGesture>(&c.control, c.page, c.view);
    }
};

class LatexTool: public BuiltinTool {
public:
    LatexTool(): BuiltinTool(TOOL_LATEX, CRSR_XTERM) {}
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        return std::make_unique<LatexGesture>(&c.control, c.page);
    }
    const xoj::stylebar::ToolStyle* style() const override { return &xoj::stylebar::colorAndWidthStyle(); }
};

class ShapeTool: public BuiltinTool {
public:
    ShapeTool(): BuiltinTool(TOOL_SHAPE) {}
    const char* currentName(const ToolHandler& tools) const override {
        return _(getShapeToolKindSpec(tools.getShapeKind()).label);
    }
    OpacityFeature fillOpacity() const override { return OPACITY_FILL_SHAPE; }
    const xoj::stylebar::ToolStyle* style() const override { return &xoj::stylebar::shapeStyle(); }
    /// Alt draws from the centre
    bool altPicksColor(DrawingType) const override { return false; }
    std::unique_ptr<InputHandler> createGesture(const GestureContext& c) const override {
        auto gesture = std::make_unique<ShapeToolHandler>(&c.control, c.page);
        gesture->setInitialHoverTarget(c.view.getBindTargetAtPress());
        return gesture;
    }
    HoverFeedback hoverFeedback(const ToolHandler& tools) const override {
        const bool linear = !isClosedKind(getShapeToolKindSpec(tools.getShapeKind()).shape);
        return linear ? HoverFeedback::BIND_TARGET : HoverFeedback::NONE;
    }
};

}  // namespace

std::unique_ptr<CanvasTool> makeBuiltinTool(ToolType type) {
    using Outline = SelectAreaTool::Outline;
    using Layers = SelectAreaTool::Layers;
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
        case TOOL_TEXT:
            return std::make_unique<TextTool>();
        case TOOL_LINK:
            return std::make_unique<LinkTool>();
        case TOOL_IMAGE:
            return std::make_unique<ImageTool>();
        case TOOL_LATEX:
            return std::make_unique<LatexTool>();
        case TOOL_SELECT_PDF_TEXT_LINEAR:
            return std::make_unique<PdfTextTool>(type, XojPdfPageSelectionStyle::Linear, CRSR_XTERM);
        case TOOL_SELECT_PDF_TEXT_RECT:
            return std::make_unique<PdfTextTool>(type, XojPdfPageSelectionStyle::Area, CRSR_TCROSS);
        case TOOL_SELECT_OBJECT:
            return std::make_unique<SelectObjectTool>();
        case TOOL_SELECT_RECT:
            return std::make_unique<SelectAreaTool>(type, Outline::BOX, Layers::ACTIVE);
        case TOOL_SELECT_REGION:
            return std::make_unique<SelectAreaTool>(type, Outline::LASSO, Layers::ACTIVE);
        case TOOL_SELECT_MULTILAYER_RECT:
            return std::make_unique<SelectAreaTool>(type, Outline::BOX, Layers::ALL);
        case TOOL_SELECT_MULTILAYER_REGION:
            return std::make_unique<SelectAreaTool>(type, Outline::LASSO, Layers::ALL);
        case TOOL_PLAY_OBJECT:
            return std::make_unique<PlayObjectTool>();
        default:
            return std::make_unique<BuiltinTool>(type);
    }
}

}  // namespace xoj::canvastool
