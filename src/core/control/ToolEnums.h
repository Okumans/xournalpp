/*
 * Xournal++
 *
 * Enum definition used for tools
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>        // for array
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view

#include "model/LineStyle.h"
#include "util/Color.h"

enum class Action : size_t;

enum ToolSize {
    TOOL_SIZE_VERY_FINE = 0,
    TOOL_SIZE_FINE,
    TOOL_SIZE_MEDIUM,
    TOOL_SIZE_THICK,
    TOOL_SIZE_VERY_THICK,
    // None has to be at the end, because this enum is used as memory offset
    TOOL_SIZE_NONE
};

static constexpr std::array<std::string_view, 6> toolSizeNames{"veryThin", "thin",      "medium",
                                                               "thick",    "veryThick", "none"};

static constexpr std::string_view toolSizeToString(ToolSize size) {
    return toolSizeNames.at(static_cast<size_t>(size));
}
ToolSize toolSizeFromString(const std::string& size);


enum DrawingType {
    /**
     * For config entry, don't change value
     */
    DRAWING_TYPE_DONT_CHANGE = 0,

    /**
     * Default drawing, nothing special
     */
    DRAWING_TYPE_DEFAULT,
    DRAWING_TYPE_LINE,
    DRAWING_TYPE_RECTANGLE,
    DRAWING_TYPE_ELLIPSE,
    DRAWING_TYPE_ARROW,
    DRAWING_TYPE_DOUBLE_ARROW,
    DRAWING_TYPE_COORDINATE_SYSTEM,
    DRAWING_TYPE_SHAPE_RECOGNIZER,
    DRAWING_TYPE_SPLINE
};
std::string_view drawingTypeToString(DrawingType type);
DrawingType drawingTypeFromString(const std::string& type);

// The numbers must agree with the action's targets in ui/mainmenubar.xml
enum ToolType {
    TOOL_NONE = 0,

    // First valid tool, often used starting Index 0
    TOOL_PEN = 1,
    TOOL_ERASER = 2,
    TOOL_HIGHLIGHTER = 3,
    TOOL_TEXT = 4,
    TOOL_IMAGE = 5,
    TOOL_SELECT_RECT = 6,
    TOOL_SELECT_REGION = 7,
    TOOL_SELECT_MULTILAYER_RECT = 8,
    TOOL_SELECT_MULTILAYER_REGION = 9,
    TOOL_SELECT_OBJECT = 10,
    TOOL_PLAY_OBJECT = 11,
    TOOL_VERTICAL_SPACE = 12,
    TOOL_HAND = 13,
    TOOL_DRAW_RECT = 14,
    TOOL_DRAW_ELLIPSE = 15,
    TOOL_DRAW_ARROW = 16,
    TOOL_DRAW_DOUBLE_ARROW = 17,
    TOOL_DRAW_COORDINATE_SYSTEM = 18,
    TOOL_DRAW_SPLINE = 19,
    TOOL_SELECT_PDF_TEXT_LINEAR = 20,
    TOOL_SELECT_PDF_TEXT_RECT = 21,
    TOOL_LASER_POINTER_PEN = 22,
    TOOL_LASER_POINTER_HIGHLIGHTER = 23,
    TOOL_LINK = 24,
    TOOL_LATEX = 25,
    TOOL_SMART_SELECT = 26,
    TOOL_SHAPE = 27,

    TOOL_END_ENTRY
};

auto isSelectToolType(ToolType type) -> bool;
auto isSelectToolTypeSingleLayer(ToolType type) -> bool;

/**
 * @brief Whether or not the tool needs the selection to be cleared when selected
 */
auto requiresClearedSelection(ToolType type) -> bool;

// The count of tools
#define TOOL_COUNT (TOOL_END_ENTRY - 1)

std::string_view toolTypeToString(ToolType type);
ToolType toolTypeFromString(const std::string& type);


enum OpacityFeature {
    OPACITY_NONE,
    OPACITY_FILL_PEN,
    OPACITY_FILL_HIGHLIGHTER,
    OPACITY_SELECT_PDF_TEXT_MARKER,
    OPACITY_FILL_SHAPE,
};
static constexpr std::array<std::string_view, 5> opacityFeatureNames{"none", "opacityFillPen", "opacityFillHighlighter",
                                                                     "opacitySelectPdfTextMarker", "opacityFillShape"};

static constexpr std::string_view opacityFeatureToString(OpacityFeature feature) {
    return opacityFeatureNames.at(static_cast<size_t>(feature));
}
OpacityFeature opacityFeatureFromString(const std::string& feature);

enum EraserType { ERASER_TYPE_NONE = 0, ERASER_TYPE_DEFAULT, ERASER_TYPE_WHITEOUT, ERASER_TYPE_DELETE_STROKE };
static constexpr std::array<std::string_view, 4> eraserTypeNames{"none", "default", "whiteout", "deleteStroke"};

static constexpr std::string_view eraserTypeToString(EraserType type) {
    return eraserTypeNames.at(static_cast<size_t>(type));
}
EraserType eraserTypeFromString(const std::string& type);


enum ToolCapabilities : unsigned int {
    TOOL_CAP_NONE = 0,
    TOOL_CAP_COLOR = 1 << 0,
    TOOL_CAP_SIZE = 1 << 1,
    // 1 << 2 ... 1 << 6: retired (ruler, rectangle, ellipse, arrow, double arrow moved to the Shape tool)
    TOOL_CAP_RECOGNIZER = 1 << 7,
    TOOL_CAP_FILL = 1 << 8,
    TOOL_CAP_SPLINE = 1 << 9,
    TOOL_CAP_LINE_STYLE = 1 << 10,
    TOOL_CAP_ALIGN = 1 << 11,
    TOOL_CAP_JUSTIFY = 1 << 12,
    /// The pen modes that draw a coordinate system
    TOOL_CAP_COORDINATE_SYSTEM = 1 << 13
};

enum StrokeType {
    STROKE_TYPE_NONE = 0,
    STROKE_TYPE_STANDARD = 1,
    STROKE_TYPE_DASHED = 2,
    STROKE_TYPE_DASHDOTTED = 3,
    STROKE_TYPE_DOTTED = 4
};

static constexpr std::array<std::string_view, 5> strokeTypeNames{"none", "standard", "dashed", "dashdot", "dot"};

auto strokeTypeFromString(const std::string& type) -> StrokeType;
auto strokeTypeToLineStyle(StrokeType type) -> LineStyle;
static constexpr auto strokeTypeToString(StrokeType type) -> std::string_view {
    return strokeTypeNames.at(static_cast<size_t>(type));
}

namespace xoj::tool {

/**
 * Declarative per-tool static metadata registry entry.
 */
struct ToolSpec {
    ToolType type = TOOL_NONE;
    std::string_view name;
    const char* displayName = "";
    unsigned int capabilities = TOOL_CAP_NONE;
    Color defaultColor = Colors::black;
    std::optional<std::array<double, 5>> defaultThickness = std::nullopt;
    bool isSelect = false;
    bool isSelectSingleLayer = false;
    bool isPdfSelection = false;
    bool isPdfMarker = false;
    bool requiresClearedSelection = false;
    bool isDrawing = false;
    bool singlePage = false;
    bool acceptsOutOfPage = false;
    bool supportsTapFilter = false;
};

/**
 * Declarative per-drawing-type metadata entry.
 */
struct DrawingTypeSpec {
    DrawingType type = DRAWING_TYPE_DONT_CHANGE;
    std::string_view name;
    const char* displayName = "";
    bool singlePage = false;
    bool acceptsOutOfPage = false;
};

constexpr size_t DRAWING_TYPE_COUNT = 10;

/// \return Whether `type` is a valid concrete tool (in `[TOOL_PEN, TOOL_END_ENTRY)`).
bool isValidToolType(ToolType type);

/// The id of the application's tool of this type ("xournalpp.pen"); empty for TOOL_NONE and unknown types
std::string builtinToolId(ToolType type);
/// The type of the application's tool with this id; TOOL_NONE for the id of any other tool
ToolType builtinToolType(std::string_view id);

/// \return The declarative metadata for `type` (falls back to `TOOL_NONE` spec when out of range).
const ToolSpec& getToolSpec(ToolType type);

/// The one name of the tool in the user interface, translated (the `displayName` of its ToolSpec)
const char* getToolDisplayName(ToolType type);

/// \return All tool metadata entries indexed by `ToolType`.
const std::array<ToolSpec, TOOL_END_ENTRY>& allToolSpecs();

/// \return The declarative metadata for `type` (falls back to `DRAWING_TYPE_DONT_CHANGE` when out of range).
const DrawingTypeSpec& getDrawingTypeSpec(DrawingType type);

/// \return The toggle action associated with a pen drawing type, or `Action::ENUMERATOR_COUNT` if none.
/// The shape drawing types (line, rectangle, ...) have none: their actions select the Shape tool.
Action drawingTypeAction(DrawingType type);

/// \return Whether the provided tool is used for selecting objects on a PDF.
bool isPdfSelectionTool(ToolType toolType);

ToolCapabilities typeToCapabilities(ToolType type);
static inline bool hasCapability(ToolType type, ToolCapabilities cap) { return (typeToCapabilities(type) & cap) != 0; }
}  // namespace xoj::tool
