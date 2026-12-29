/*
 * Xournal++
 *
 * Handles Tools
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>        // for array
#include <functional>   // for function
#include <memory>       // for unique_ptr
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

#include "control/ShapeToolKind.h"  // for ShapeToolKind
#include "control/ToolEnums.h"      // for ToolSize, ToolType, Draw...
#include "control/canvastool/CanvasToolRegistry.h"
#include "control/settings/SettingsEnums.h"  // for Button
#include "model/ShapeTypes.h"                // for PathMode, ShapeStyle, ShapeCorners
#include "util/Color.h"                      // for Color

#include "Tool.h"  // for Tool

class LineStyle;
class SElement;
class Settings;
class TextAlignment;

namespace xoj::stylebar {
struct StyleEdit;
}  // namespace xoj::stylebar


// enum for ptrs that are dynamically pointing to different tools
/**
 * @brief Enum for ptrs that are dynamically pointing to different tools
 *  - active: describes the currently active tool used for drawing
 *  - toolbar: describes the tool currently selected in the toolbar
 *
 * These tools are to be distinguished from ButtonTools which are mostly static
 * apart from changes to the Config
 *
 */
enum SelectedTool { active, toolbar };

/// Hears of changes of what the tools draw with, to show them
class ToolStyleListener {
public:
    /**
     * @brief Update the Cursor and the Toolbar based on the active color
     *
     */
    virtual void toolColorChanged() = 0;
    /**
     * @brief Change the color of the current selection based on the active Tool
     *
     */
    virtual void changeColorOfSelection() = 0;
    virtual void toolSizeChanged() = 0;
    virtual void toolFillChanged() = 0;
    virtual void toolLineStyleChanged() = 0;
    virtual void eraserTypeChanged() = 0;
    /// A setting of the Shape tool changed (kind, corners, fill colour, head style or opacity)
    virtual void toolShapeSettingsChanged() = 0;

    virtual ~ToolStyleListener() = default;
};

/// Hears when another tool is in use
class ToolChangeListener {
public:
    virtual void toolChanged() = 0;
    /**
     * A tool is going away: what it has going on on the canvas has to be dropped now, leaving nothing behind.
     * @param inUse it is the tool of the current input
     */
    virtual void toolRemoved(const xoj::canvastool::CanvasTool&, bool /*inUse*/) {}

    virtual ~ToolChangeListener() = default;
};

/// For one who hears both
class ToolListener: public ToolChangeListener, public ToolStyleListener {
public:
    ~ToolListener() override;
};

class ToolHandler: private xoj::canvastool::CanvasToolListener {
public:
    using ToolChangedCallback = std::function<void(ToolType)>;
    /// setListeners() must follow before a setting of a tool is changed. Loading the settings tells nobody.
    explicit ToolHandler(Settings* settings);
    ToolHandler(ToolListener* stateChangedListener, Settings* settings);
    void setListeners(ToolChangeListener& tool, ToolStyleListener& style);
    virtual ~ToolHandler();

    /**
     * @brief Reset the Button tool with a new tooltype
     *
     * @param id the tool of the button. A button has none if the id is empty or there is no such tool (now)
     * @param button button which should be set
     */
    void resetButtonTool(std::string_view id, Button button);
    void resetButtonTool(ToolType type, Button button);

    /// Whether the button has a tool of its own now
    bool hasButtonTool(Button button) const { return getButtonTool(button) != nullptr; }

    /// What the tool with this id is set to in the toolbar; nullptr if there is no such tool
    Tool* findTool(std::string_view id) const;

    /// The program ends: a tool which is removed from now on is forgotten without telling anyone
    void close() { closed = true; }

    /**
     * The tool which was in use when the settings were saved is taken up again if it is added before this call, that
     * is while the program starts.
     */
    void stopAwaitingTool() { awaitedTool.clear(); }

    /**
     * Select the color for the active tool and under certain circumstances toolbar selected tool
     *
     * If the current tool does not have the color capability but the toolbar selected tool has
     * the color can be set for the toolbar selected tool.
     * This is indicated by a little pen shown on top of the color in the UI.
     *
     * @param color Color
     * @param userSelection
     * 			true if the user selected the color
     * 			false if the color is selected by a tool change
     * 			and therefore should not be applied to a selection
     */
    void setColor(Color color, bool userSelection);

    /**
     * @brief Set the color for a Button
     * This is a separate function from `setColor` to prevent mixup of different usecases.
     *
     * @param color color to be set
     * @param button button to set color for
     */
    void setButtonColor(Color color, Button button);

    /**
     * @brief Get the Color of the active tool
     *
     * @return Color of active tool
     */
    Color getColor() const;

    /**
     * @brief Get the Color of the active tool except the alpha value is replaced by 0xFF
     */
    Color getColorMaskAlpha() const;

    /**
     * @brief Enable/disable fill for the tool selected in the toolbar
     *
     * @param fill whether fill should be enabled
     * @param fireEvent whether a toolFillChanged event should be fired
     */
    void setFillEnabled(bool fill);

    /**
     * @brief Get the Fill of the active tool
     *
     * @return -1 if fill is disabled
     * @return int > 0 otherwise
     */
    int getFill() const;

    /// The opacity setting which the "fill opacity" command changes for the active tool; OPACITY_NONE: there is none
    OpacityFeature getFillOpacityFeature() const;

    /// The fill opacity of the toolbar's Shape tool
    void setShapeFillAlpha(int alpha);
    int getShapeFillAlpha() const;

    /**
     * @brief Get the Drawing Type one of selected tools
     *
     * @param selectedTool by the default the active one
     * @return DrawingType
     */
    DrawingType getDrawingType(SelectedTool selectedTool = SelectedTool::active) const;

    /**
     * @brief Set the Drawing Type of the toolbar selected tool
     * @note It is safer to always set the toolbar tool as the active tool could be pointing to a button tool which
     * could lead to hard to debug behaviour
     *
     * @param drawingType
     */
    void setDrawingType(DrawingType drawingType);

    /**
     * @brief Set the Button Drawing Type  of the button tool
     *
     * @param drawingType
     * @param button button tool to be selected
     */
    void setButtonDrawingType(DrawingType drawingType, Button button);

    /**
     * @brief Set the Stroke Type of a button tool
     *
     * @param strokeType The stroke type to apply
     * @param button The button tool to change
     */
    void setButtonStrokeType(StrokeType strokeType, Button button);
    void setButtonStrokeType(const LineStyle& lineStyle, Button button);

    /**
     * @brief Get the Line Style of active tool
     *
     * @return const LineStyle&
     */
    const LineStyle& getLineStyle() const;

    /**
     * @brief Get the Size of one of the selected tools
     *
     * @param selectedTool
     * @return ToolSize
     */
    ToolSize getSize(SelectedTool selectedTool = SelectedTool::active) const;

    /**
     * @brief Set the Size of toolbar selected tool
     * @note It is safer to always set the toolbar tool as the active tool could be pointing to a button tool which
     * could lead to hard to debug behaviour
     *
     * @param size is clamped to be within the defined range [0,5)
     */
    void setSize(ToolSize size);

    /**
     * @brief Set the Button Size
     *
     * @param size is clamped to be within the defined range [0,5)
     * @param button size will be applied to
     */
    void setButtonSize(ToolSize size, Button button);

    /**
     * @brief Get the Thickness of the active tool
     *
     * @return double
     */
    double getThickness() const;

    void setLineStyle(const LineStyle& style);

    ToolSize getPenSize() const;
    ToolSize getEraserSize() const;
    ToolSize getHighlighterSize() const;
    void setPenSize(ToolSize size);
    void setEraserSize(ToolSize size);
    void setHighlighterSize(ToolSize size);

    void setPenFillEnabled(bool fill);
    bool getPenFillEnabled() const;
    void setPenFill(int alpha);
    int getPenFill() const;

    void setHighlighterFillEnabled(bool fill);
    bool getHighlighterFillEnabled() const;
    void setHighlighterFill(int alpha);
    int getHighlighterFill() const;

    void setSelectPDFTextMarkerOpacity(int alpha);
    int getSelectPDFTextMarkerOpacity() const;

    /// The Shape tool in use: the active tool if it is a Shape tool, else the toolbar's Shape tool
    Tool& shapeTool() const;

    /**
     * Settings of the Shape tool (TOOL_SHAPE). They apply to the Shape tool in use: the active tool if it is a Shape
     * tool (e.g. a button tool), else the toolbar's Shape tool. Setting them never changes the selected tool.
     */
    void setShapeKind(ShapeToolKind kind);
    ShapeToolKind getShapeKind() const;
    void setShapeCorners(ShapeCorners corners);
    ShapeCorners getShapeCorners() const;
    /// nullopt: fill in the Shape tool's colour. The alpha channel is ignored (the fill opacity is the tool's
    /// fillAlpha)
    void setShapeFillColor(std::optional<Color> color);
    std::optional<Color> getShapeFillColor() const;
    /// The head drawn wherever the current kind has a head
    void setShapeHeadStyle(ArrowHead head);
    ArrowHead getShapeHeadStyle() const;
    /// Whole-shape opacity, clamped to [0, 1]
    void setShapeOpacity(double opacity);
    double getShapeOpacity() const;
    /// Path interpolation mode for linear shapes
    void setShapePathMode(PathMode mode);
    PathMode getShapePathMode() const;

    /**
     * @brief The style of the next shape drawn with the Shape tool: thickness, line style, fill (own fill colour or
     * the tool colour, at the fill opacity, when fill is enabled), corners and the heads of the current kind.
     */
    ShapeStyle currentShapeStyle() const;

    /**
     * @brief What the style row shows in Tool mode: the settings of the toolbar's Shape tool (TOOL_SHAPE), whichever
     * tool is active. toolbarShapeStyle() is the style of the next shape it draws.
     */
    ShapeStyle toolbarShapeStyle() const;
    ShapeToolKind getToolbarShapeKind() const;
    ArrowHead getToolbarShapeHeadStyle() const;
    PathMode getToolbarShapePathMode() const;

    /**
     * @brief Applies a change of the shape style row to the toolbar's Shape tool, getTool(TOOL_SHAPE): never to the pen
     * nor to a button tool. The colour does not recolour the selection. A width matching none of the thickness
     * presets is ignored.
     */
    void applyShapeStyleEdit(const xoj::stylebar::StyleEdit& edit);

    /**
     * @brief Copy the toolbar Shape tool's shape settings (corners, fill) to a button tool
     * @param kind The kind the button draws; if empty, the toolbar Shape tool's kind
     */
    void setButtonShapeSettings(Button button, std::optional<ShapeToolKind> kind = std::nullopt);

    TextAlignment getTextAlignment() const;
    void setTextAlignment(TextAlignment a);
    bool getTextJustify() const;
    void setTextJustify(bool j);

    /// The highlight (background color, with its opacity) of texts used last: what turning the highlight on applies
    Color getTextHighlightColor() const;
    void setTextHighlightColor(Color color);

    /**
     * Formatting a new, empty text box starts with (session only, never written to the settings).
     * Stored on the Text tool. Callers must tell the style bar (Control::getStyleBarController()->notifyChanged()).
     */
    bool getTextDefaultBold() const;
    void setTextDefaultBold(bool bold);
    bool getTextDefaultItalic() const;
    void setTextDefaultItalic(bool italic);
    /// Bitmask of Text::InlineAttribute
    uint32_t getTextDefaultAttributes() const;
    /// @param attribute one Text::InlineAttribute. Enabling SUPERSCRIPT disables SUBSCRIPT and vice versa.
    void setTextDefaultAttribute(uint32_t attribute, bool enabled);

    /**
     * @brief Set the toolbar selected tool to the type
     * This will also point the active tool to the same tool as the toolbar selected tool.
     * This ensure that the toolbar and the cursor are correctly updated right after selecting the tool in the toolbar.
     *
     * @param type
     */
    void selectTool(ToolType type);

    /// The tools which can be selected. A tool added here is selected by its id
    xoj::canvastool::CanvasToolRegistry& getToolRegistry() { return canvasTools; }

    /**
     * @brief Set the toolbar and the active tool to the registered tool with this id
     * @return false if there is no such tool
     */
    bool selectTool(std::string_view id);

    /**
     * @brief Get the Tool Type of active tool
     *
     * @return ToolType
     */
    ToolType getToolType() const;

    /// How the active tool behaves
    const xoj::canvastool::CanvasTool& activeCanvasTool() const;
    /// The one chosen, also while a button or a gesture uses another, see getToolbarToolType()
    const xoj::canvastool::CanvasTool& toolbarCanvasTool() const;

    /**
     * @brief Get the Tool Type of the tool selected in the toolbar
     * Unlike getToolType(), it does not follow the temporary switches of a gesture (button tools, middle-drag pan,
     * the stylus eraser tip, a drag in the margin).
     */
    ToolType getToolbarToolType() const;
    /// The tool selected in the toolbar
    Tool& toolbarTool() const;

    /**
     * @brief Update the Toolbar and the cursor based on the active Tool
     *
     */
    void fireToolChanged() const;

    /**
     * @brief Listen for tool changes.
     *
     * Different from the listener given to the constructor -- [listener]
     * here only listens for when the current tool is changed to another.
     *
     * @param listener A callback, called when the user/client
     *  changes tools.
     */
    void addToolChangedListener(ToolChangedCallback listener);

    /**
     * @brief Get the Tool of a certain type
     *
     * @param type
     * @return Tool&
     */
    Tool& getTool(ToolType type) const;

    /**
     * @brief Get the active Tool, returns nullptr if no tool is active
     *
     * @return Tool*
     */
    Tool* getActiveTool() const;

    /**
     * @brief Set the Eraser Type of the Eraser in the toolbar
     * @note Here the Eraser Tool in the toolbar is changed regardless of the the tool currently selected.
     * This is necessary to allow users to change the Eraser type for their Button Tools while having another tool
     * active. This is relevant in case of Eraser Type being set to "Don't Change" for the button.
     *
     * @param eraserType
     */
    void setEraserType(EraserType eraserType);

    /**
     * @brief Set the Button Eraser Type
     *
     * @param eraserType
     * @param button
     */
    void setButtonEraserType(EraserType eraserType, Button button);

    /**
     * @brief Get the Eraser Type
     * If the currently active Tool is an eraser it's type is returned (relevant for Buttontools).
     * If the currently active Tool is not a eraser the erasertype of the eraser in the toolbar is obtained.
     *
     * @param selectedTool
     * @return EraserType
     */
    EraserType getEraserType() const;

    /**
     * @brief Check whether the selectedTool has a certain capability
     *
     * @param cap
     * @param selectedTool
     * @return true if tool has the capability
     * @return false if tool does not have the capability
     */
    bool hasCapability(ToolCapabilities cap, SelectedTool selectedTool = SelectedTool::active) const;

    /**
     * @brief Check whether the active tool is a Drawing tool.
     * Drawing tools are considered all tools that directly change the canvas.
     * Right now these are:
     *  - Highlighter
     *  - Pen
     *  - Eraser
     *
     * @return true if active tool is a drawing tool
     * @return false if active tool is no drawing tool
     */
    bool isDrawingTool() const;

    void saveState() const;
    void loadState();

    void loadButtonSettings();

    /**
     * @brief Point the active tool to the corresponding button tool if it is not already pointing to it
     *
     * @param button Button tool which should be pointed to
     * @return true if the active toolpointer was changed
     * @return false if the active toolpointer was not changed (it was already pointing to the right button)
     */
    bool pointActiveToolToButtonTool(Button button);
    /**
     * @brief Point the active tool to the tool of the given type
     *
     * @param type ToolType the tool type to switch to
     * @return true if the active toolpointer was changed
     * @return false if the active toolpointer was not changed (it was already pointing to the given tool type)
     */
    bool pointActiveToolToToolType(ToolType type);
    /**
     * @brief Point the active tool to tool selected in the toolbar
     *
     * @return true if the active toolpointer was changed
     * @return false if the active toolpointer was not changed (it was already pointing to the toolbar-tool)
     */
    bool pointActiveToolToToolbarTool();

    [[maybe_unused]] std::array<std::unique_ptr<Tool>, TOOL_COUNT> const& getTools() const;

    /**
     * Change the selection tools capabilities, depending on the selected elements
     */
    void setSelectionEditTools(bool setColor, bool setSize, bool setFill, bool setLineStyle);

    const double* getToolThickness(ToolType type) const;

    /**
     * Returns whether the current tool will create an element that may only reside on a single page even when the
     * pointer moves to another
     * @return
     */
    bool isSinglePageTool() const;

    /**
     * Returns whether the current tool accepts events from outside the page input started in (i.e. events
     * should not be clamped to the page)
     */
    bool acceptsOutOfPageEvents() const;

    /**
     * @brief Whether the tool supports short taps filtering (for selection)
     * see Preferences->Drawing Area->Action on Tool tap
     */
    bool supportsTapFilter() const;

protected:
    void initTools();

private:
    static ShapeStyle shapeStyleOf(const Tool& shapeTool);

    void toolAdded(const xoj::canvastool::CanvasTool& tool) override;
    void toolRemoved(const xoj::canvastool::CanvasTool& tool) override;

    /// The settings of one tool, as they are in the settings file
    void writeToolState(SElement& st, const Tool& tool) const;
    /// @param migratedShapeKind gets the shape kind of a former shape drawing mode, if none is there yet
    void readToolState(SElement& st, Tool& tool, std::optional<ShapeToolKind>& migratedShapeKind) const;
    /// The settings of an added tool which the settings have from before
    void readAddedToolState(Tool& tool) const;

    /// Before the tools, which point into it
    xoj::canvastool::CanvasToolRegistry canvasTools;
    std::array<std::unique_ptr<Tool>, TOOL_COUNT> tools;
    std::unique_ptr<Tool> noneTool;

    /// State of the tools which are not the application's own (type TOOL_NONE)
    std::vector<std::unique_ptr<Tool>> addedTools;
    xoj::util::Registration listening;
    /// The id of the saved tool, while it may still be added
    std::string awaitedTool;
    bool closed = false;

    /**
     * @brief Get the Button Tool pointer based on enum
     *
     * @param button
     * @return Tool*
     */
    Tool* getButtonTool(Button button) const;

    /**
     * @brief Get the Selected Tool pointer based on enum
     *
     * @param selectedTool
     * @return Tool*
     */
    Tool* getSelectedTool(SelectedTool selectedTool) const;

    // active Tool which is used for drawing
    Tool* activeTool = nullptr;

    // tool which is selected in the toolbar
    Tool* toolbarSelectedTool = nullptr;

    // tools set for the different Buttons
    std::unique_ptr<Tool> stylusButton1Tool;
    std::unique_ptr<Tool> stylusButton2Tool;
    std::unique_ptr<Tool> eraserButtonTool;
    std::unique_ptr<Tool> mouseLeftButtonTool;
    std::unique_ptr<Tool> mouseMiddleButtonTool;
    std::unique_ptr<Tool> mouseRightButtonTool;
    std::unique_ptr<Tool> mouseButton4Tool;
    std::unique_ptr<Tool> mouseButton5Tool;
    std::unique_ptr<Tool> touchDrawingButtonTool;

    std::vector<ToolChangedCallback> toolChangeListeners;

    ToolChangeListener* changeListener = nullptr;
    ToolStyleListener* styleListener = nullptr;
    Settings* settings = nullptr;
};
