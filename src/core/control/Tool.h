/*
 * Xournal++
 *
 * A tool
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <cstdint>   // for uint32_t
#include <optional>  // for optional
#include <string>    // for string

#include "control/ShapeToolKind.h"  // for ShapeToolKind
#include "control/ToolEnums.h"      // for ToolType, ToolCapabilities, ToolSize
#include "model/HighlightPresets.h"
#include "model/ShapeTypes.h"  // for ArrowHead, PathMode, ShapeCorners
#include "util/Color.h"        // for Color

#include "ToolBase.h"  // for ToolBase


namespace xoj::canvastool {
class CanvasTool;
}

class Tool: public ToolBase {
public:
    /**
     * @brief number of different sizes defined for tools with Size capability
     *
     */
    static constexpr int toolSizes = 5;

    /// @param canvasTool how the tool behaves; it must outlive this object
    explicit Tool(const xoj::canvastool::CanvasTool& canvasTool);
    /**
     * @brief Construct a new Tool object based on another tool.
     * @param t tool to use as basis for new copy.
     */
    Tool(const Tool& t);
    ~Tool() override;

public:
    std::string getName() const;

    ToolType getToolType() const;

    const xoj::canvastool::CanvasTool& getCanvasTool() const { return *canvasTool; }

    bool hasCapability(ToolCapabilities cap) const;

    double getThickness(ToolSize size) const;

    /**
     * @brief Check whether the tool is a Drawing tool.
     * Drawing tools are considered all tools that directly change the canvas.
     * Right now these are:
     *  - Highlighter
     *  - Pen
     *  - Eraser
     *
     * @return true if tool is a drawing tool
     * @return false if tool is no drawing tool
     */
    bool isDrawingTool() const;

protected:
    void setCapability(ToolCapabilities capability, bool enabled);

private:
    void operator=(const Tool& t);

private:
    const xoj::canvastool::CanvasTool* canvasTool;
    std::string name;
    ToolType type;

    std::optional<std::array<double, toolSizes>> thickness;

    ToolCapabilities capabilities;

    // Settings used only by TOOL_SHAPE
    ShapeToolKind shapeKind = ShapeToolKind::Rectangle;
    ShapeCorners shapeCorners = ShapeCorners::Round;
    /// nullopt = fill in the tool colour; the alpha channel is ignored (the fill opacity is fillAlpha)
    std::optional<Color> shapeFillColor;
    /// The head drawn wherever the current kind has a head
    ArrowHead shapeHeadStyle = ArrowHead::Arrow;
    /// Whole-shape opacity, in [0, 1]
    double shapeOpacity = 1.0;
    /// Path interpolation mode for linear shapes
    PathMode shapePathMode = PathMode::Curved;

    /// Used only by TOOL_TEXT: the highlight applied last, with its opacity
    Color textHighlightColor = xoj::highlight::defaultTextColor();

    // Session defaults used only by TOOL_TEXT: the formatting a new, empty text box starts with. Not persisted.
    bool textDefaultBold = false;
    bool textDefaultItalic = false;
    /// Bitmask of Text::InlineAttribute (SUPERSCRIPT and SUBSCRIPT are mutually exclusive)
    uint32_t textDefaultAttributes = 0;

    friend class ToolHandler;
};
