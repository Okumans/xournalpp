#include "ToolHandler.h"

#include <algorithm>  // for clamp
#include <cstdint>    // for uint32_t
#include <cstdio>     // for size_t
#include <optional>   // for nullopt, optional
#include <string>     // for operator==, string, basic_string
#include <utility>    // for move

#include <glib.h>  // for g_warning, g_error

#include "control/Tool.h"  // for Tool, Tool::toolSizes
#include "control/settings/ButtonConfig.h"
#include "control/settings/Settings.h"       // for SElement, Settings
#include "control/stylebar/StyleBarModel.h"  // for StyleEdit
#include "model/ShapeTypes.h"                // for ArrowHead, clampShapeOpacity
#include "model/StrokeStyle.h"               // for StrokeStyle
#include "model/Text.h"                      // for Text::withAttribute
#include "model/TextAlignment.h"
#include "util/Assert.h"
#include "util/Color.h"
#include "util/Stacktrace.h"  // for Stac...
#include "util/safe_casts.h"  // for as_unsigned


class LineStyle;


ToolListener::~ToolListener() = default;

namespace {
/// Under "tools" in the settings: the settings of the tools which are not the application's own, by their id
constexpr const char* ADDED_TOOLS = "registered";

constexpr std::array<Button, 9> TOOL_BUTTONS{
        Button::BUTTON_ERASER,     Button::BUTTON_STYLUS_ONE,   Button::BUTTON_STYLUS_TWO,
        Button::BUTTON_MOUSE_LEFT, Button::BUTTON_MOUSE_MIDDLE, Button::BUTTON_MOUSE_RIGHT,
        Button::BUTTON_MOUSE_4,    Button::BUTTON_MOUSE_5,      Button::BUTTON_TOUCH};
}  // namespace

ToolHandler::ToolHandler(Settings* settings): settings(settings) {
    initTools();
    listening = canvasTools.listen(*this);
}

ToolHandler::ToolHandler(ToolListener* stateChangeListener, Settings* settings): ToolHandler(settings) {
    setListeners(*stateChangeListener, *stateChangeListener);
}

void ToolHandler::setListeners(ToolChangeListener& tool, ToolStyleListener& style) {
    changeListener = &tool;
    styleListener = &style;
}

class ToolSelectPDFText: public Tool {
public:
    explicit ToolSelectPDFText(const xoj::canvastool::CanvasTool& canvasTool): Tool(canvasTool) {
        // The base constructor cannot dispatch the virtual setter. Apply it
        // once more so a marker color without an alpha component gets the
        // default marker opacity.
        setColor(canvasTool.spec().defaultColor);
    }

    ~ToolSelectPDFText() override {};

    void setColor(Color color) override {
        if (color.alpha == 0) {
            color.alpha = DEFAULT_SELECT_PDF_TEXT_MARKER_OPACITY;
        }
        Tool::setColor(color);
    }

private:
    static const int DEFAULT_SELECT_PDF_TEXT_MARKER_OPACITY = 60;
};

void ToolHandler::initTools() {
    this->noneTool = std::make_unique<Tool>(this->canvasTools.of(TOOL_NONE));

    for (size_t i = TOOL_PEN; i < TOOL_END_ENTRY; ++i) {
        const auto& canvasTool = this->canvasTools.of(static_cast<ToolType>(i));
        if (canvasTool.spec().isPdfMarker) {
            tools[i - TOOL_PEN] = std::make_unique<ToolSelectPDFText>(canvasTool);
        } else {
            tools[i - TOOL_PEN] = std::make_unique<Tool>(canvasTool);
        }
    }

    // Smart Select is the tool of a fresh configuration; loadState() restores the saved one of existing users.
    this->toolbarSelectedTool = &getTool(TOOL_SMART_SELECT);
    this->activeTool = &getTool(TOOL_SMART_SELECT);
}

ToolHandler::~ToolHandler() {
    // Do not delete settings!
    this->settings = nullptr;
}

void ToolHandler::setEraserType(EraserType eraserType) {
    Tool& tool = this->getTool(TOOL_ERASER);
    tool.setEraserType(eraserType);
    this->styleListener->eraserTypeChanged();
}

void ToolHandler::setButtonEraserType(EraserType eraserType, Button button) {
    Tool* tool = getButtonTool(button);
    xoj_assert(tool);
    tool->setEraserType(eraserType);
}

auto ToolHandler::getEraserType() const -> EraserType {
    // if active tool is eraser get its type
    if (this->activeTool->type == TOOL_ERASER)
        return this->activeTool->getEraserType();
    else  // otherwise get EraserType of Toolbar Eraser
        return this->getTool(TOOL_ERASER).getEraserType();
}

void ToolHandler::selectTool(ToolType type) {
    if (!xoj::tool::isValidToolType(type)) {
        g_warning("unknown tool selected: %i\n", type);
        return;
    }
    this->toolbarSelectedTool = &getTool(type);
    // set activeTool is necessary for fireToolChanged()
    // if called after this method
    // to result in the correct Button shown as active
    this->activeTool = this->toolbarSelectedTool;
}

bool ToolHandler::selectTool(std::string_view id) {
    const auto* canvasTool = this->canvasTools.find(id);
    if (!canvasTool) {
        return false;
    }
    if (const ToolType type = canvasTool->spec().type; type != TOOL_NONE) {
        selectTool(type);
        return true;
    }
    this->toolbarSelectedTool = findTool(id);
    this->activeTool = this->toolbarSelectedTool;
    return true;
}

auto ToolHandler::findTool(std::string_view id) const -> Tool* {
    if (const ToolType type = xoj::tool::builtinToolType(id); type != TOOL_NONE) {
        return &getTool(type);
    }
    const auto it = std::find_if(this->addedTools.begin(), this->addedTools.end(),
                                 [id](const auto& t) { return t->getCanvasTool().id() == id; });
    return it == this->addedTools.end() ? nullptr : it->get();
}

void ToolHandler::toolAdded(const xoj::canvastool::CanvasTool& tool) {
    auto& added = *this->addedTools.emplace_back(std::make_unique<Tool>(tool));
    readAddedToolState(added);

    for (Button button: TOOL_BUTTONS) {
        const ButtonConfig* cfg = settings->getButtonConfig(button);
        if (cfg->getToolId() == tool.id()) {
            cfg->initButton(this, button);
        }
    }

    if (this->awaitedTool == tool.id()) {
        this->awaitedTool.clear();
        this->toolbarSelectedTool = &added;
        this->activeTool = &added;
        if (this->changeListener) {
            fireToolChanged();
        }
    }
}

void ToolHandler::toolRemoved(const xoj::canvastool::CanvasTool& tool) {
    const auto it = std::find_if(this->addedTools.begin(), this->addedTools.end(),
                                 [&tool](const auto& t) { return &t->getCanvasTool() == &tool; });
    if (it == this->addedTools.end()) {
        return;
    }
    const bool inUse = &this->activeTool->getCanvasTool() == &tool;
    if (!this->closed && this->changeListener) {
        this->changeListener->toolRemoved(tool, inUse);
    }

    // Its settings stay, for the next time it is there
    SElement& s = settings->getCustomElement("tools").child(ADDED_TOOLS).child(tool.id());
    s.clear();
    writeToolState(s, **it);
    settings->customSettingsChanged(SettingsGroup::None);

    // Alive until no pointer to it is left
    const std::unique_ptr<Tool> removed = std::move(*it);
    this->addedTools.erase(it);

    for (Button button: TOOL_BUTTONS) {
        if (const Tool* t = getButtonTool(button); t && &t->getCanvasTool() == &tool) {
            resetButtonTool(std::string_view(), button);
        }
    }

    const bool toolbarGone = this->toolbarSelectedTool == removed.get();
    if (toolbarGone) {
        // The default tool of the settings; the one of a fresh configuration if that is not there either
        Tool* temporary = this->activeTool == removed.get() ? nullptr : this->activeTool;
        this->toolbarSelectedTool = &getTool(TOOL_SMART_SELECT);
        this->activeTool = this->toolbarSelectedTool;
        if (!this->closed && this->styleListener) {
            settings->getButtonConfig(Button::BUTTON_DEFAULT)->applyConfigToToolbarTool(this);
        }
        if (temporary) {
            this->activeTool = temporary;
        }
    } else if (this->activeTool == removed.get()) {
        this->activeTool = this->toolbarSelectedTool;
    }

    if (!this->closed && this->changeListener && (inUse || toolbarGone)) {
        fireToolChanged();
    }
}

void ToolHandler::fireToolChanged() const {
    for (auto&& listener: this->toolChangeListeners) {
        listener(this->activeTool->type);
    }

    changeListener->toolChanged();
}

void ToolHandler::addToolChangedListener(ToolChangedCallback listener) {
    toolChangeListeners.emplace_back(std::move(listener));
}

auto ToolHandler::getTool(ToolType type) const -> Tool& {
    if (!xoj::tool::isValidToolType(type)) {
        g_warning("ToolHandler::getTool: Invalid tool type %d", static_cast<int>(type));
        return *(this->noneTool);
    }
    return *(this->tools[type - TOOL_PEN]);
}

auto ToolHandler::getActiveTool() const -> Tool* { return this->activeTool; }

auto ToolHandler::getToolType() const -> ToolType {
    Tool* tool = this->activeTool;
    return tool->type;
}

auto ToolHandler::getToolbarToolType() const -> ToolType { return this->toolbarSelectedTool->type; }

auto ToolHandler::toolbarTool() const -> Tool& { return *this->toolbarSelectedTool; }

auto ToolHandler::hasCapability(ToolCapabilities cap, SelectedTool selectedTool) const -> bool {
    Tool* tool = getSelectedTool(selectedTool);
    return (tool->capabilities & cap) != 0;
}

auto ToolHandler::isDrawingTool() const -> bool {
    Tool* tool = this->activeTool;
    return tool->isDrawingTool();
}

auto ToolHandler::getSize(SelectedTool selectedTool) const -> ToolSize {
    Tool* tool = getSelectedTool(selectedTool);
    return tool->getSize();
}

auto ToolHandler::getPenSize() const -> ToolSize { return getTool(TOOL_PEN).getSize(); }

auto ToolHandler::getEraserSize() const -> ToolSize { return getTool(TOOL_ERASER).getSize(); }

auto ToolHandler::getHighlighterSize() const -> ToolSize { return getTool(TOOL_HIGHLIGHTER).getSize(); }

void ToolHandler::setPenSize(ToolSize size) {
    getTool(TOOL_PEN).setSize(size);

    if (this->activeTool->type == TOOL_PEN) {
        this->styleListener->toolSizeChanged();
    }
}

void ToolHandler::setEraserSize(ToolSize size) {
    getTool(TOOL_ERASER).setSize(size);

    if (this->activeTool->type == TOOL_ERASER) {
        this->styleListener->toolSizeChanged();
    }
}

void ToolHandler::setHighlighterSize(ToolSize size) {
    getTool(TOOL_HIGHLIGHTER).setSize(size);

    if (this->activeTool->type == TOOL_HIGHLIGHTER) {
        this->styleListener->toolSizeChanged();
    }
}

void ToolHandler::setPenFillEnabled(bool fill) {
    getTool(TOOL_PEN).setFill(fill);

    if (this->activeTool->type == TOOL_PEN) {
        this->styleListener->toolFillChanged();
    }
}

auto ToolHandler::getPenFillEnabled() const -> bool { return getTool(TOOL_PEN).getFill(); }

void ToolHandler::setPenFill(int alpha) { getTool(TOOL_PEN).setFillAlpha(alpha); }

auto ToolHandler::getPenFill() const -> int { return getTool(TOOL_PEN).getFillAlpha(); }

void ToolHandler::setHighlighterFillEnabled(bool fill) {
    getTool(TOOL_HIGHLIGHTER).setFill(fill);

    if (this->activeTool->type == TOOL_HIGHLIGHTER) {
        this->styleListener->toolFillChanged();
    }
}

auto ToolHandler::getHighlighterFillEnabled() const -> bool { return getTool(TOOL_HIGHLIGHTER).getFill(); }

void ToolHandler::setHighlighterFill(int alpha) { getTool(TOOL_HIGHLIGHTER).setFillAlpha(alpha); }

auto ToolHandler::getHighlighterFill() const -> int { return getTool(TOOL_HIGHLIGHTER).getFillAlpha(); }

static void inline setColorAlpha(Tool& tool, int alpha) {
    if (tool.hasCapability(TOOL_CAP_COLOR)) {
        Color color = tool.getColor();
        color.alpha = static_cast<uint8_t>(alpha);
        tool.setColor(color);
    } else {
        g_warning("setColorAlpha : tool='%s' has no color capability!", tool.getName().c_str());
        Stacktrace::printStacktrace();
    }
}

void ToolHandler::setSelectPDFTextMarkerOpacity(int alpha) {
    // Use same marker opacity for 'select linear pdf text' or 'select pdf text in rectangle'
    setColorAlpha(this->getTool(TOOL_SELECT_PDF_TEXT_LINEAR), alpha);
    setColorAlpha(this->getTool(TOOL_SELECT_PDF_TEXT_RECT), alpha);
    setColorAlpha(this->getTool(TOOL_SMART_SELECT), alpha);
}

auto ToolHandler::getSelectPDFTextMarkerOpacity() const -> int {
    // Use same marker opacity for 'select linear pdf text' or 'select pdf text in rectangle'
    return this->getTool(TOOL_SELECT_PDF_TEXT_LINEAR).getColor().alpha;
}

auto ToolHandler::shapeTool() const -> Tool& {
    if (this->activeTool->type == TOOL_SHAPE) {
        return *this->activeTool;
    }
    return getTool(TOOL_SHAPE);
}

void ToolHandler::setShapeKind(ShapeToolKind kind) {
    Tool& tool = shapeTool();
    if (tool.shapeKind != kind) {
        tool.shapeKind = kind;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapeKind() const -> ShapeToolKind { return shapeTool().shapeKind; }

void ToolHandler::setShapeCorners(ShapeCorners corners) {
    Tool& tool = shapeTool();
    if (tool.shapeCorners != corners) {
        tool.shapeCorners = corners;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapeCorners() const -> ShapeCorners { return shapeTool().shapeCorners; }

void ToolHandler::setShapeFillColor(std::optional<Color> color) {
    Tool& tool = shapeTool();
    if (tool.shapeFillColor != color) {
        tool.shapeFillColor = color;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapeFillColor() const -> std::optional<Color> { return shapeTool().shapeFillColor; }

void ToolHandler::setShapeHeadStyle(ArrowHead head) {
    Tool& tool = shapeTool();
    if (tool.shapeHeadStyle != head) {
        tool.shapeHeadStyle = head;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapeHeadStyle() const -> ArrowHead { return shapeTool().shapeHeadStyle; }

void ToolHandler::setShapeOpacity(double opacity) {
    Tool& tool = shapeTool();
    opacity = clampShapeOpacity(opacity);
    if (tool.shapeOpacity != opacity) {
        tool.shapeOpacity = opacity;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapeOpacity() const -> double { return shapeTool().shapeOpacity; }

void ToolHandler::setShapePathMode(PathMode mode) {
    Tool& tool = shapeTool();
    if (tool.shapePathMode != mode) {
        tool.shapePathMode = mode;
        styleListener->toolShapeSettingsChanged();
    }
}

auto ToolHandler::getShapePathMode() const -> PathMode { return shapeTool().shapePathMode; }

auto ToolHandler::shapeStyleOf(const Tool& tool) -> ShapeStyle {
    const auto& kind = getShapeToolKindSpec(tool.shapeKind);

    ShapeStyle style;
    if (tool.thickness && tool.getSize() != TOOL_SIZE_NONE) {
        style.width = tool.thickness.value()[tool.getSize()];
    }
    style.lineStyle = tool.getLineStyle();
    if (tool.getFill()) {
        Color fill = tool.shapeFillColor.value_or(tool.getColor());
        fill.alpha = static_cast<uint8_t>(std::clamp(tool.getFillAlpha(), 0, 255));
        style.fill = fill;
    }
    style.corners = tool.shapeCorners;
    style.startHead = kind.start == ArrowHead::None ? ArrowHead::None : tool.shapeHeadStyle;
    style.endHead = kind.end == ArrowHead::None ? ArrowHead::None : tool.shapeHeadStyle;
    style.pathMode = tool.shapePathMode;
    style.opacity = tool.shapeOpacity;
    return style;
}

auto ToolHandler::currentShapeStyle() const -> ShapeStyle { return shapeStyleOf(shapeTool()); }

auto ToolHandler::toolbarShapeStyle() const -> ShapeStyle { return shapeStyleOf(getTool(TOOL_SHAPE)); }

auto ToolHandler::getToolbarShapeKind() const -> ShapeToolKind { return getTool(TOOL_SHAPE).shapeKind; }

auto ToolHandler::getToolbarShapeHeadStyle() const -> ArrowHead { return getTool(TOOL_SHAPE).shapeHeadStyle; }

auto ToolHandler::getToolbarShapePathMode() const -> PathMode { return getTool(TOOL_SHAPE).shapePathMode; }

void ToolHandler::applyShapeStyleEdit(const xoj::stylebar::StyleEdit& edit) {
    // The toolbar's Shape tool, not shapeTool(): a button tool mapped to the Shape tool may be active mid-gesture
    Tool& tool = getTool(TOOL_SHAPE);
    bool shapeSettingsChanged = false;

    if (edit.color) {
        // Set directly, not through setColor(color, true): that would recolour the selection
        Color color = *edit.color;
        color.alpha = tool.getColor().alpha;
        tool.setColor(color);
        styleListener->toolColorChanged();
    }
    if (edit.width && tool.thickness) {
        if (auto size = xoj::stylebar::matchToolSize(*edit.width, *tool.thickness)) {
            tool.setSize(*size);
            styleListener->toolSizeChanged();
        }
    }
    if (edit.lineStyle) {
        tool.setLineStyle(*edit.lineStyle);
        styleListener->toolLineStyleChanged();
    }
    if (edit.fill) {
        if (*edit.fill) {
            Color fill = **edit.fill;
            tool.setFill(true);
            tool.setFillAlpha(fill.alpha);
            // The alpha of the fill colour is the fill opacity, stored apart
            fill.alpha = 0xff;
            if (tool.shapeFillColor != fill) {
                tool.shapeFillColor = fill;
                shapeSettingsChanged = true;
            }
        } else {
            tool.setFill(false);
        }
        styleListener->toolFillChanged();
    }
    if (edit.fillAlpha) {
        // Only the opacity: a fill in the tool colour keeps following the tool colour. Stored even while there is no
        // fill, for the next fill to turn on with.
        tool.setFillAlpha(*edit.fillAlpha);
        styleListener->toolFillChanged();
    }
    if (edit.corners && tool.shapeCorners != *edit.corners) {
        tool.shapeCorners = *edit.corners;
        shapeSettingsChanged = true;
    }
    if (edit.startHead || edit.endHead) {
        // The tool has one head style, drawn wherever the kind has a head
        const ArrowHead head = edit.startHead && *edit.startHead != ArrowHead::None ? *edit.startHead :
                               edit.endHead                                         ? *edit.endHead :
                                                                                      ArrowHead::None;
        if (head != ArrowHead::None && tool.shapeHeadStyle != head) {
            tool.shapeHeadStyle = head;
            shapeSettingsChanged = true;
        }
    }
    if (edit.pathMode && tool.shapePathMode != *edit.pathMode) {
        tool.shapePathMode = *edit.pathMode;
        shapeSettingsChanged = true;
    }
    if (edit.opacity) {
        const double opacity = clampShapeOpacity(*edit.opacity);
        if (tool.shapeOpacity != opacity) {
            tool.shapeOpacity = opacity;
            shapeSettingsChanged = true;
        }
    }
    if (shapeSettingsChanged) {
        styleListener->toolShapeSettingsChanged();
    }
}

void ToolHandler::setButtonShapeSettings(Button button, std::optional<ShapeToolKind> kind) {
    Tool* tool = getButtonTool(button);
    xoj_assert(tool);
    const Tool& from = getTool(TOOL_SHAPE);
    tool->shapeKind = kind.value_or(from.shapeKind);
    tool->shapeCorners = from.shapeCorners;
    tool->shapeFillColor = from.shapeFillColor;
    tool->shapeHeadStyle = from.shapeHeadStyle;
    tool->shapePathMode = from.shapePathMode;
    tool->shapeOpacity = from.shapeOpacity;
    tool->setFill(from.getFill());
    tool->setFillAlpha(from.getFillAlpha());
}

void ToolHandler::setTextAlignment(TextAlignment a) { this->getTool(TOOL_TEXT).setTextAlignment(a); }

auto ToolHandler::getTextAlignment() const -> TextAlignment { return this->getTool(TOOL_TEXT).getTextAlignment(); }

void ToolHandler::setTextJustify(bool j) { this->getTool(TOOL_TEXT).setTextJustify(j); }

auto ToolHandler::getTextJustify() const -> bool { return this->getTool(TOOL_TEXT).getTextJustify(); }

auto ToolHandler::getTextHighlightColor() const -> Color { return getTool(TOOL_TEXT).textHighlightColor; }

void ToolHandler::setTextHighlightColor(Color color) { getTool(TOOL_TEXT).textHighlightColor = color; }

auto ToolHandler::getTextDefaultBold() const -> bool { return getTool(TOOL_TEXT).textDefaultBold; }

void ToolHandler::setTextDefaultBold(bool bold) { getTool(TOOL_TEXT).textDefaultBold = bold; }

auto ToolHandler::getTextDefaultItalic() const -> bool { return getTool(TOOL_TEXT).textDefaultItalic; }

void ToolHandler::setTextDefaultItalic(bool italic) { getTool(TOOL_TEXT).textDefaultItalic = italic; }

auto ToolHandler::getTextDefaultAttributes() const -> uint32_t { return getTool(TOOL_TEXT).textDefaultAttributes; }

void ToolHandler::setTextDefaultAttribute(uint32_t attribute, bool enabled) {
    Tool& tool = getTool(TOOL_TEXT);
    tool.textDefaultAttributes =
            Text::withAttribute(tool.textDefaultAttributes, static_cast<Text::InlineAttribute>(attribute), enabled);
}

auto ToolHandler::getThickness() const -> double {
    Tool* tool = this->activeTool;
    if (tool->thickness) {
        return tool->thickness.value()[tool->getSize()];
    }

    g_warning("Request size of \"%s\"", tool->getName().c_str());
    return 0;
}

void ToolHandler::setSize(ToolSize size) {
    ToolSize clippedSize = std::clamp(size, TOOL_SIZE_VERY_FINE, TOOL_SIZE_VERY_THICK);
    if (clippedSize != size)
        g_warning("ToolHandler::setSize: Invalid size! %i", size);

    Tool* tool = this->toolbarSelectedTool;
    tool->setSize(clippedSize);
    this->styleListener->toolSizeChanged();
}

void ToolHandler::setButtonSize(ToolSize size, Button button) {
    ToolSize clippedSize = std::clamp(size, TOOL_SIZE_VERY_FINE, TOOL_SIZE_VERY_THICK);
    if (clippedSize != size)
        g_warning("ToolHandler::setSize: Invalid size! %i", size);

    Tool* tool = getButtonTool(button);
    xoj_assert(tool);
    tool->setSize(clippedSize);
}

void ToolHandler::setLineStyle(const LineStyle& style) {
    Tool* tool = this->toolbarSelectedTool;
    tool->setLineStyle(style);
    this->styleListener->toolLineStyleChanged();
}

void ToolHandler::setColor(Color color, bool userSelection) {
    if (this->activeTool != this->toolbarSelectedTool && !this->hasCapability(TOOL_CAP_COLOR, SelectedTool::active)) {
        this->toolbarSelectedTool->setColor(color);
    }
    Tool* tool = this->activeTool;
    int currentAlpha = tool->getColor().alpha;
    tool->setColor(color);
    this->styleListener->toolColorChanged();
    if (userSelection) {
        // ensure that tool color alpha is re-applied on new selected color;
        setColorAlpha(*tool, currentAlpha);
        this->styleListener->changeColorOfSelection();
    }
}

void ToolHandler::setButtonColor(Color color, Button button) {
    Tool* tool = this->getButtonTool(button);
    xoj_assert(tool);
    tool->setColor(color);
}

auto ToolHandler::getColor() const -> Color { return this->activeTool->getColor(); }

auto ToolHandler::getColorMaskAlpha() const -> Color {
    Color c = this->activeTool->getColor();
    c.alpha = 0xff;
    return c;
}

void ToolHandler::setFillEnabled(bool fill) {
    Tool* tool = this->toolbarSelectedTool;
    tool->setFill(fill);
    this->styleListener->toolFillChanged();
}

auto ToolHandler::getFill() const -> int {
    Tool* tool = this->activeTool;
    if (!tool->getFill()) {
        return -1;
    }
    return tool->getFillAlpha();
}

auto ToolHandler::getFillOpacityFeature() const -> OpacityFeature {
    const Tool* tool = this->activeTool;
    return tool->hasCapability(TOOL_CAP_FILL) ? tool->getCanvasTool().fillOpacity() : OPACITY_NONE;
}

void ToolHandler::setShapeFillAlpha(int alpha) {
    xoj::stylebar::StyleEdit edit;
    edit.fillAlpha = static_cast<uint8_t>(std::clamp(alpha, 0, 255));
    applyShapeStyleEdit(edit);
}

auto ToolHandler::getShapeFillAlpha() const -> int { return getTool(TOOL_SHAPE).getFillAlpha(); }

auto ToolHandler::getLineStyle() const -> const LineStyle& {
    Tool* tool = this->activeTool;
    return tool->getLineStyle();
}

auto ToolHandler::getDrawingType(SelectedTool selectedTool) const -> DrawingType {
    Tool* tool = getSelectedTool(selectedTool);
    return tool->getDrawingType();
}

void ToolHandler::setDrawingType(DrawingType drawingType) {
    Tool* tool = this->toolbarSelectedTool;
    tool->setDrawingType(drawingType);
}

void ToolHandler::setButtonDrawingType(DrawingType drawingType, Button button) {
    Tool* tool = getButtonTool(button);
    xoj_assert(tool);
    tool->setDrawingType(drawingType);
}

void ToolHandler::setButtonStrokeType(StrokeType strokeType, Button button) {
    this->setButtonStrokeType(strokeTypeToLineStyle(strokeType), button);
}

void ToolHandler::setButtonStrokeType(const LineStyle& lineStyle, Button button) {
    Tool* tool = getButtonTool(button);
    xoj_assert(tool);
    tool->setLineStyle(lineStyle);
}

auto ToolHandler::getTools() const -> std::array<std::unique_ptr<Tool>, TOOL_COUNT> const& { return tools; }

void ToolHandler::saveState() const {
    SElement& s = settings->getCustomElement("tools");
    // The entries of the tools which are there are written anew. Those of others (a plugin which is off, a newer
    // version) stay as they are.
    s.attributes().clear();

    // Not the active one: that can be the tool of a held button
    s.setString("current", this->toolbarSelectedTool->getName());

    for (auto&& tool: tools) {
        SElement& st = s.child(tool->getName());
        st.clear();
        writeToolState(st, *tool);
    }
    for (auto&& tool: addedTools) {
        SElement& st = s.child(ADDED_TOOLS).child(tool->getCanvasTool().id());
        st.clear();
        writeToolState(st, *tool);
    }

    settings->customSettingsChanged(SettingsGroup::None);
}

void ToolHandler::writeToolState(SElement& st, const Tool& tool) const {
    static constexpr unsigned int DRAWING_TYPE_CAPS =
            TOOL_CAP_RECOGNIZER | TOOL_CAP_SPLINE | TOOL_CAP_COORDINATE_SYSTEM;
    if (tool.hasCapability(TOOL_CAP_COLOR)) {
        st.setIntHex("color", int(uint32_t(tool.getColor())));
    }

    if (tool.capabilities & DRAWING_TYPE_CAPS) {
        st.setString("drawingType", drawingTypeToString(tool.getDrawingType()).data());
    }

    if (tool.hasCapability(TOOL_CAP_SIZE)) {
        std::string value;
        switch (tool.getSize()) {
            case TOOL_SIZE_VERY_FINE:
                value = "VERY_FINE";
                break;
            case TOOL_SIZE_FINE:
                value = "THIN";
                break;
            case TOOL_SIZE_MEDIUM:
                value = "MEDIUM";
                break;
            case TOOL_SIZE_THICK:
                value = "BIG";
                break;
            case TOOL_SIZE_VERY_THICK:
                value = "VERY_BIG";
                break;
            default:
                value = "";
        }

        st.setString("size", value);
    }

    if (tool.hasCapability(TOOL_CAP_FILL)) {
        st.setInt("fill", tool.getFill());
        st.setInt("fillAlpha", tool.getFillAlpha());
    }

    if (tool.hasCapability(TOOL_CAP_LINE_STYLE)) {
        st.setString("style", StrokeStyle::formatStyle(tool.getLineStyle()));
    }

    if (tool.type == TOOL_ERASER) {
        if (tool.getEraserType() == ERASER_TYPE_DELETE_STROKE) {
            st.setString("type", "deleteStroke");
        } else if (tool.getEraserType() == ERASER_TYPE_WHITEOUT) {
            st.setString("type", "whiteout");
        } else  // ERASER_TYPE_DEFAULT
        {
            st.setString("type", "default");
        }
    }

    if (tool.hasCapability(TOOL_CAP_ALIGN)) {
        st.setInt("align", static_cast<int>(tool.getTextAlignment()));
    }

    if (tool.hasCapability(TOOL_CAP_JUSTIFY)) {
        st.setBool("justify", tool.getTextJustify());
    }

    if (tool.type == TOOL_TEXT) {
        st.setIntHex("textHighlightColor", int(uint32_t(tool.textHighlightColor)));
    }

    if (tool.type == TOOL_SHAPE) {
        st.setString("shapeKind", std::string(getShapeToolKindSpec(tool.shapeKind).name));
        st.setString("shapeCorners", std::string(toString(tool.shapeCorners)));
        if (tool.shapeFillColor) {
            st.setIntHex("shapeFillColor", int(uint32_t(*tool.shapeFillColor)));
        }
        st.setString("shapeHeadStyle", std::string(toString(tool.shapeHeadStyle)));
        st.setString("shapePathMode", std::string(toString(tool.shapePathMode)));
        st.setDouble("shapeOpacity", tool.shapeOpacity);
    }
}

void ToolHandler::loadState() {
    SElement& s = settings->getCustomElement("tools");

    std::string selectedTool;
    if (s.getString("current", selectedTool)) {
        // Shape kind of the first pen/highlighter found in a former shape drawing mode (settings before TOOL_SHAPE)
        std::optional<ShapeToolKind> migratedShapeKind;

        this->awaitedTool = selectedTool;
        for (auto&& tool: tools) {
            SElement& st = s.child(tool->getName());

            if (selectedTool == tool->getName()) {
                this->activeTool = tool.get();
                this->toolbarSelectedTool = tool.get();
                this->awaitedTool.clear();
            }
            readToolState(st, *tool, migratedShapeKind);
        }
        for (auto&& tool: addedTools) {
            readAddedToolState(*tool);
            if (selectedTool == tool->getCanvasTool().id()) {
                this->activeTool = tool.get();
                this->toolbarSelectedTool = tool.get();
                this->awaitedTool.clear();
            }
        }

        if (migratedShapeKind) {
            getTool(TOOL_SHAPE).shapeKind = *migratedShapeKind;
        }
    }
}

void ToolHandler::readAddedToolState(Tool& tool) const {
    auto& entries = settings->getCustomElement("tools").children();
    if (auto added = entries.find(ADDED_TOOLS); added != entries.end()) {
        auto& byId = added->second.children();
        if (auto it = byId.find(tool.getCanvasTool().id()); it != byId.end()) {
            std::optional<ShapeToolKind> unused;
            readToolState(it->second, tool, unused);
        }
    }
}

void ToolHandler::readToolState(SElement& st, Tool& tool, std::optional<ShapeToolKind>& migratedShapeKind) const {
    int iColor{};
    if (tool.hasCapability(TOOL_CAP_COLOR) && st.getInt("color", iColor)) {
        tool.setColor(Color(as_unsigned(iColor)));
    }

    std::string drawingType;
    if (st.getString("drawingType", drawingType)) {
        DrawingType type = drawingTypeFromString(drawingType);
        if (auto kind = shapeToolKindForDrawingType(type);
            kind && (tool.type == TOOL_PEN || tool.type == TOOL_HIGHLIGHTER)) {
            // Shapes are drawn with the Shape tool now
            g_message("Settings: the %s drawing type \"%s\" moved to the Shape tool", tool.getName().c_str(),
                      drawingType.c_str());
            type = DRAWING_TYPE_DEFAULT;
            if (!migratedShapeKind) {
                migratedShapeKind = *kind;
            }
        }
        tool.setDrawingType(type);
    }

    int fill = -1;
    if (st.getInt("fill", fill)) {
        tool.setFill(fill);
    }
    int fillAlpha = -1;
    if (st.getInt("fillAlpha", fillAlpha)) {
        tool.setFillAlpha(fillAlpha);
    }

    std::string style;
    if (st.getString("style", style)) {
        tool.setLineStyle(StrokeStyle::parseStyle(style));
    }

    std::string value;
    if (tool.hasCapability(TOOL_CAP_SIZE) && st.getString("size", value)) {
        if (value == "VERY_FINE") {
            tool.setSize(TOOL_SIZE_VERY_FINE);
        } else if (value == "THIN") {
            tool.setSize(TOOL_SIZE_FINE);
        } else if (value == "MEDIUM") {
            tool.setSize(TOOL_SIZE_MEDIUM);
        } else if (value == "BIG") {
            tool.setSize(TOOL_SIZE_THICK);
        } else if (value == "VERY_BIG") {
            tool.setSize(TOOL_SIZE_VERY_THICK);
        } else {
            g_warning("Settings::Unknown tool size: %s\n", value.c_str());
        }
    }

    if (tool.type == TOOL_ERASER) {
        std::string type;

        if (st.getString("type", type)) {
            if (type == "deleteStroke") {
                tool.setEraserType(ERASER_TYPE_DELETE_STROKE);
            } else if (type == "whiteout") {
                tool.setEraserType(ERASER_TYPE_WHITEOUT);
            } else {
                tool.setEraserType(ERASER_TYPE_DEFAULT);
            }
        }
    }

    int align;
    if (tool.hasCapability(TOOL_CAP_ALIGN) && st.getInt("align", align)) {
        TextAlignment al = static_cast<TextAlignment::Value>(align);
        al.validate();
        tool.setTextAlignment(al);
    }

    bool justify;
    if (tool.hasCapability(TOOL_CAP_JUSTIFY) && st.getBool("justify", justify)) {
        tool.setTextJustify(justify);
    }

    if (int iHighlight{}; tool.type == TOOL_TEXT && st.getInt("textHighlightColor", iHighlight)) {
        // An invisible highlight would make the button do nothing
        if (const Color highlight(as_unsigned(iHighlight)); highlight.alpha != 0) {
            tool.textHighlightColor = highlight;
        }
    }

    if (tool.type == TOOL_SHAPE) {
        std::string str;
        if (st.getString("shapeKind", str)) {
            if (auto kind = shapeToolKindFromString(str)) {
                tool.shapeKind = *kind;
                migratedShapeKind.reset();  // saved by a version with the Shape tool: keep it
            }
        }
        if (st.getString("shapeCorners", str)) {
            if (auto corners = shapeCornersFromString(str)) {
                tool.shapeCorners = *corners;
            }
        }
        if (int iFill{}; st.getInt("shapeFillColor", iFill)) {
            tool.shapeFillColor = Color(as_unsigned(iFill));
        }
        if (st.getString("shapeHeadStyle", str)) {
            tool.shapeHeadStyle = arrowHeadFromString(str).value_or(ArrowHead::Arrow);
        }
        if (st.getString("shapePathMode", str)) {
            tool.shapePathMode = pathModeFromString(str).value_or(PathMode::Curved);
        }
        if (double opacity{}; st.getDouble("shapeOpacity", opacity)) {
            tool.shapeOpacity = clampShapeOpacity(opacity);
        }
    }
}

void ToolHandler::loadButtonSettings() {
    for (Button b: TOOL_BUTTONS) {
        settings->getButtonConfig(b)->initButton(this, b);
    }
}

bool ToolHandler::pointActiveToolToButtonTool(Button button) {
    Tool* tool = getButtonTool(button);
    if (!tool || this->activeTool == tool) {
        return false;
    }
    this->activeTool = tool;
    return true;
}

bool ToolHandler::pointActiveToolToToolType(ToolType type) {
    if (!xoj::tool::isValidToolType(type)) {
        g_warning("ToolHandler::pointActiveToolToToolType: Invalid tool type %d", static_cast<int>(type));
        return false;
    }
    if (this->activeTool->type == type) {
        return false;
    }
    this->activeTool = &getTool(type);
    return true;
}

bool ToolHandler::pointActiveToolToToolbarTool() {
    if (this->activeTool == this->toolbarSelectedTool)
        return false;
    this->activeTool = this->toolbarSelectedTool;
    return true;
}

auto ToolHandler::getToolThickness(ToolType type) const -> const double* {
    if (!xoj::tool::isValidToolType(type)) {
        g_warning("ToolHandler::getToolThickness: Invalid tool type %d", static_cast<int>(type));
        return nullptr;
    }
    const auto& thickness = this->tools[type - TOOL_PEN]->thickness;
    return thickness ? thickness->data() : nullptr;
}

/**
 * Change the selection tools capabilities, depending on the selected elements
 */
void ToolHandler::setSelectionEditTools(bool setColor, bool setSize, bool setFill, bool setLineStyle) {
    // For all selection tools, apply the features
    auto apply = [&](Tool* t) {
        const auto& spec = t->getCanvasTool().spec();
        if (!spec.isSelect) {
            return;
        }
        // A select tool with a colour of its own (Smart Select: of the PDF marker) keeps it. Its other editing
        // capabilities follow the currently selected objects.
        const bool ownColor = (spec.capabilities & TOOL_CAP_COLOR) != 0;
        t->setCapability(TOOL_CAP_COLOR, ownColor || setColor);
        t->setCapability(TOOL_CAP_SIZE, setSize);
        t->setCapability(TOOL_CAP_FILL, setFill);
        t->setCapability(TOOL_CAP_LINE_STYLE, setLineStyle);
        t->setSize(TOOL_SIZE_NONE);
        if (!ownColor) {
            t->setColor(Colors::white);
        }
        t->setFill(false);
    };
    for (auto& t: this->tools) {
        apply(t.get());
    }
    for (auto& t: this->addedTools) {
        apply(t.get());
    }

    if (this->activeCanvasTool().spec().isSelect || this->activeTool->type == TOOL_PLAY_OBJECT) {
        this->styleListener->toolColorChanged();
        this->styleListener->toolSizeChanged();
        this->styleListener->toolFillChanged();
        this->styleListener->toolLineStyleChanged();
        this->fireToolChanged();
    }
}

auto ToolHandler::toolbarCanvasTool() const -> const xoj::canvastool::CanvasTool& {
    return this->toolbarSelectedTool->getCanvasTool();
}

auto ToolHandler::activeCanvasTool() const -> const xoj::canvastool::CanvasTool& {
    return this->activeTool->getCanvasTool();
}

auto ToolHandler::isSinglePageTool() const -> bool { return activeCanvasTool().staysOnPage(getDrawingType()); }

auto ToolHandler::acceptsOutOfPageEvents() const -> bool {
    return activeCanvasTool().takesEventsOffPage(getDrawingType());
}

auto ToolHandler::supportsTapFilter() const -> bool { return activeCanvasTool().spec().supportsTapFilter; }

auto ToolHandler::getSelectedTool(SelectedTool selectedTool) const -> Tool* {
    switch (selectedTool) {
        case SelectedTool::active:
            return this->activeTool;
        case SelectedTool::toolbar:
            return this->toolbarSelectedTool;
        default:
            g_error("This button does not exist.");
    }
}

auto ToolHandler::getButtonTool(Button button) const -> Tool* {
    switch (button) {
        case Button::BUTTON_ERASER:
            return this->eraserButtonTool.get();
        case Button::BUTTON_STYLUS_ONE:
            return this->stylusButton1Tool.get();
        case Button::BUTTON_STYLUS_TWO:
            return this->stylusButton2Tool.get();
        case Button::BUTTON_MOUSE_LEFT:
            return this->mouseLeftButtonTool.get();
        case Button::BUTTON_MOUSE_MIDDLE:
            return this->mouseMiddleButtonTool.get();
        case Button::BUTTON_MOUSE_RIGHT:
            return this->mouseRightButtonTool.get();
        case Button::BUTTON_MOUSE_4:
            return this->mouseButton4Tool.get();
        case Button::BUTTON_MOUSE_5:
            return this->mouseButton5Tool.get();
        case Button::BUTTON_TOUCH:
            return this->touchDrawingButtonTool.get();
        default:
            g_error("This button is not defined for ToolHandler.");
    }
}

void ToolHandler::resetButtonTool(ToolType type, Button button) {
    resetButtonTool(std::string_view(xoj::tool::builtinToolId(type)), button);
}

void ToolHandler::resetButtonTool(std::string_view id, Button button) {
    const Tool* toolbar = findTool(id);
    auto t = toolbar ? std::make_unique<Tool>(*toolbar) : nullptr;
    // The active tool must not be left pointing to the one which is replaced
    if (const Tool* old = getButtonTool(button); old && this->activeTool == old) {
        this->activeTool = this->toolbarSelectedTool;
    }
    switch (button) {
        case Button::BUTTON_ERASER:
            this->eraserButtonTool = std::move(t);
            break;
        case Button::BUTTON_STYLUS_ONE:
            this->stylusButton1Tool = std::move(t);
            break;
        case Button::BUTTON_STYLUS_TWO:
            this->stylusButton2Tool = std::move(t);
            break;
        case Button::BUTTON_MOUSE_LEFT:
            this->mouseLeftButtonTool = std::move(t);
            break;
        case Button::BUTTON_MOUSE_MIDDLE:
            this->mouseMiddleButtonTool = std::move(t);
            break;
        case Button::BUTTON_MOUSE_RIGHT:
            this->mouseRightButtonTool = std::move(t);
            break;
        case Button::BUTTON_MOUSE_4:
            this->mouseButton4Tool = std::move(t);
            break;
        case Button::BUTTON_MOUSE_5:
            this->mouseButton5Tool = std::move(t);
            break;
        case Button::BUTTON_TOUCH:
            this->touchDrawingButtonTool = std::move(t);
            break;
        default:
            g_error("This button is not defined for ToolHandler.");
    }
}
