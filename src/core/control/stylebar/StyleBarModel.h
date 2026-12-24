/*
 * Xournal++
 *
 * Pure logic behind the contextual style bar: edits, state of a context, visible groups and overflow
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>        // for array
#include <cstddef>      // for size_t
#include <cstdint>      // for uint8_t
#include <iterator>     // for begin, end
#include <optional>     // for optional
#include <string>       // for string
#include <type_traits>  // for decay_t
#include <vector>       // for vector

#include "control/Tool.h"         // for Tool
#include "control/ToolEnums.h"    // for ToolSize, EraserType
#include "model/Font.h"           // for XojFont
#include "model/HighlightPresets.h"  // for defaultTextColor
#include "model/LineStyle.h"      // for LineStyle
#include "model/LinkTarget.h"     // for LinkTargetPtr
#include "model/ShapeTypes.h"     // for ShapeKind, ShapeStyle, ShapeCorners, PathMode, ArrowHead
#include "model/TextAlignment.h"  // for TextAlignment
#include "util/Color.h"           // for Color

class Shape;
class Text;

namespace xoj::stylebar {

/// The stroke colour and the style of a shape
struct ShapeLook {
    Color color;
    ShapeStyle style;

    bool operator==(const ShapeLook&) const = default;
};

/// nullopt = the elements differ
template <class T>
using Mixed = std::optional<T>;

/// The value of `get` over all items (pointers), or nullopt if they differ or there are none
template <class Items, class Get>
auto uniform(const Items& items, Get get) -> Mixed<std::decay_t<decltype(get(*std::begin(items)))>> {
    if (std::begin(items) == std::end(items)) {
        return std::nullopt;
    }
    auto first = get(*std::begin(items));
    for (const auto& item: items) {
        if (!(get(item) == first)) {
            return std::nullopt;
        }
    }
    return first;
}

/// Same four values (and order) as EditSelection::OrderChange
enum class OrderChange { BringToFront, BringForward, SendBackward, SendToBack };

/**
 * Declaration order is the display order, and the priority order: the last groups collapse into the overflow menu
 * first. At most 32 groups (XojStyleRowBox keeps a bit mask of them).
 */
enum class StyleGroup {
    Stroke,
    Fill,
    EraserMode,
    Width,
    LineStyle,
    DrawingMode,
    Corners,
    Path,
    Heads,
    Font,
    TextStyle,
    TextColor,
    TextAlign,
    Opacity,
    Link,
    Order
};

/// The number of groups: size every per-group array from it
constexpr size_t STYLE_GROUP_COUNT = static_cast<size_t>(StyleGroup::Order) + 1;
static_assert(STYLE_GROUP_COUNT <= 32, "XojStyleRowBox stores the groups in a 32 bit mask");

/// What the bar is about. TextEditor > Selection > Tool.
enum class ContextKind { Hidden, TextEditor, Selection, Tool };

/**
 * How the Fill group behaves
 *  - None: no Fill group
 *  - ShapeColor: a shape fill: nullopt (no fill) or a colour, whose alpha is the fill opacity
 * (StyleEdit::fill/fillAlpha)
 *  - StrokeToggle: the fill of a pen/highlighter stroke: on/off in the stroke's colour, with an opacity
 *    (StyleEdit::strokeFill/strokeFillAlpha)
 */
enum class FillMode { None, ShapeColor, StrokeToggle };

/// A change requested from the bar. Every field left as nullopt stays unchanged.
struct StyleEdit {
    /// Stroke colour; its alpha is forced to 255 (an element keeps its own alpha)
    std::optional<Color> color;
    /// Shapes. Engaged but empty removes the fill
    std::optional<std::optional<Color>> fill;
    /// Shapes. Only the opacity (0-255) of the fill, keeping its colour. Ignored where there is no fill (the Shape tool
    /// stores it for the next fill). Applied after `fill`.
    std::optional<uint8_t> fillAlpha;
    /// Pen and highlighter strokes, and the Pen and Highlighter tools: turns the fill on or off
    std::optional<bool> strokeFill;
    /// Pen and highlighter strokes, and tools: the opacity (0-255) of the fill
    std::optional<uint8_t> strokeFillAlpha;
    /// The Eraser tool
    std::optional<EraserType> eraserType;
    /// An absolute width, for every element or tool concerned
    std::optional<double> width;
    /// One of the tool sizes: the width follows from the thickness tables of each kind of element/tool
    std::optional<ToolSize> toolSize;
    std::optional<LineStyle> lineStyle;
    /// Pen and Highlighter tools: drawing mode (default/freehand, coordinate system, spline, shape recognizer)
    std::optional<DrawingType> drawingType;
    /// Ignored unless the kind is Rectangle or Diamond
    std::optional<ShapeCorners> corners;
    /// Ignored unless the kind is Line or Arrow
    std::optional<PathMode> pathMode;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> startHead;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> endHead;
    /// Shapes. Clamped to [0, 1]
    std::optional<double> opacity;

    /// Text: the family, keeping weight, style and size of every run
    std::optional<std::string> fontFamily;
    /// Text: a complete font (family, weight, style, size)
    std::optional<XojFont> font;
    /// Text and shape labels: the font size in points (the whole text, style runs included)
    std::optional<double> fontSize;
    /// Text: added to the size of every run (the editor: of the selection or of the typing font)
    std::optional<double> fontSizeDelta;
    std::optional<bool> bold;
    std::optional<bool> italic;
    std::optional<bool> underline;
    std::optional<bool> strikethrough;
    /// Enabling it disables subscript and vice versa
    std::optional<bool> superscript;
    std::optional<bool> subscript;
    /// Text and shape labels: colour of the whole text, independent of the stroke colour; its alpha is forced to 255
    std::optional<Color> textColor;
    /// Text: the background colour, with its alpha. Engaged but empty removes it
    std::optional<std::optional<Color>> textHighlight;
    /// Text and closed shape labels (a linear shape's label is always centred)
    std::optional<TextAlignment::Value> textAlignment;
    std::optional<bool> textJustify;

    std::optional<OrderChange> order;

    /// Whether the edit changes the label of a shape (the rest of the edit then needs no label)
    bool touchesLabel() const { return fontSize || textAlignment || textColor; }
};

/// Applies the edit to the look of a shape of the given kind. Fields that do not apply to the kind are skipped.
/// The label fields are not part of the look: see applyLabelEdit.
ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const StyleEdit& edit);

/// Applies the label fields (fontSize, textAlignment, textColor) of the edit to a label (a copy: the shape's own label
/// is replaced through Shape::setLabel). Fields that do not apply to the kind are skipped. A size or colour edit covers
/// the whole text, style runs included.
void applyLabelEdit(ShapeKind kind, Text& label, const StyleEdit& edit);

/// The part of an edit the bar may apply to a selection. While a shape label is being edited the label fields are
/// dropped: the editor owns a copy of the label and writes it back when it ends, over any change made meanwhile.
StyleEdit allowedSelectionEdit(StyleEdit edit, bool labelEditorOpen);

/// Applies the text fields of the edit (fontFamily, font, fontSize, fontSizeDelta, bold, italic, underline,
/// strikethrough, superscript, subscript, textColor, textHighlight, textAlignment, textJustify) to
/// a whole text box: its base font and
/// every style run. Fields that are not text fields are ignored.
void applyTextEdit(Text& text, const StyleEdit& edit);

/// What a selection needs to know about the tools to apply an edit
struct StyleApplyContext {
    struct KindWidths {
        double pen = 0;
        double highlighter = 0;
        double shape = 0;
    };
    /// When engaged, replaces StyleEdit::width: the width each kind of element gets (tool size changes)
    std::optional<KindWidths> widths;
    /// The opacity (0-255) a fill is turned on with when the edit gives none
    uint8_t penFillAlpha = 128;
    uint8_t highlighterFillAlpha = 128;
};

/// What the bar shows. Fields that do not belong to the context are left default (and their group is not visible).
struct StyleBarState {
    ContextKind kind = ContextKind::Hidden;
    /// Identifies the target (mode, selected elements, open editor): it changes when the bar must close its popovers.
    /// Rebuilding the selection around the same elements keeps it; selecting other elements changes it. 0 when Hidden.
    size_t targetKey = 0;
    /// The groups to show, in display order (see visibleGroups)
    std::vector<StyleGroup> groups;

    // ---- Which groups apply
    bool showStroke = false;
    /// When true, the Stroke group caption reads "Color" instead of "Stroke" (e.g. LaTeX tool / TexImage selection)
    bool colorOnlyLabel = false;
    FillMode fillMode = FillMode::None;
    bool showEraserMode = false;
    bool showWidth = false;
    bool showLineStyle = false;
    bool showDrawingMode = false;
    bool showOpacity = false;
    /// The Font group: family and size when showFontFamily, else the size only (label of a shape)
    bool showFont = false;
    bool showFontFamily = false;
    bool showTextStyle = false;
    bool showTextColor = false;
    /// The highlight button next to the text colour
    bool showTextHighlight = false;
    /// The L/C/R buttons
    bool showTextAlign = false;
    /// The justify toggle next to the alignment
    bool showTextJustify = false;
    bool canLink = false;
    bool canOrder = false;
    /// Shape kinds
    bool allClosed = false;
    /// All Rectangle or Diamond
    bool allCornered = false;
    bool allLinear = false;
    bool showHeads = false;

    // ---- Values. Empty Mixed = the elements differ (or no value).
    Mixed<Color> color;
    /// ShapeColor. Outer nullopt = the fills differ; inner nullopt = none of them has a fill
    Mixed<std::optional<Color>> fill;
    /// StrokeToggle: whether the fill is on (Mixed), and its opacity 0-255 (the tool's or the first element's)
    Mixed<bool> strokeFilled;
    std::optional<uint8_t> strokeFillAlpha;
    /// The fill opacity stored in the Shape tool, whether or not it has a fill (Tool context only)
    std::optional<uint8_t> toolFillAlpha;
    Mixed<EraserType> eraserType;
    /// The thickness per tool size, of the tool or of the single kind of stroke selected (see matchToolSize)
    std::optional<std::array<double, Tool::toolSizes>> widthTable;
    Mixed<double> width;
    Mixed<ToolSize> toolSize;
    Mixed<LineStyle> lineStyle;
    Mixed<DrawingType> drawingType;
    Mixed<ShapeCorners> corners;
    Mixed<PathMode> pathMode;
    Mixed<ArrowHead> startHead;
    Mixed<ArrowHead> endHead;
    /// The head the Shape tool draws (Tool context only)
    std::optional<ArrowHead> toolHeadStyle;
    Mixed<double> opacity;

    Mixed<std::string> fontFamily;
    Mixed<double> fontSize;
    Mixed<bool> textBold;
    Mixed<bool> textItalic;
    Mixed<bool> textUnderline;
    Mixed<bool> textStrikethrough;
    Mixed<bool> textSuperscript;
    Mixed<bool> textSubscript;
    Mixed<Color> textColor;
    /// Outer nullopt = the highlights differ; inner nullopt = no highlight
    Mixed<std::optional<Color>> textHighlight;
    /// The highlight used last: what one click applies
    Color lastTextHighlight = xoj::highlight::defaultTextColor();
    Mixed<TextAlignment::Value> textAlignment;
    Mixed<bool> textJustify;
    /// The link of the elements: nullptr if none of them has one
    Mixed<LinkTargetPtr> link;

    // ---- Selection description
    size_t count = 0;
    size_t shapeCount = 0;
    bool hasShapes = false;
    bool hasStrokes = false;
    bool hasPenStrokes = false;
    bool hasHighlighterStrokes = false;
    bool hasText = false;
    /// Every shape has a label (and there is at least one shape): only then the shape's text groups apply
    bool hasLabel = false;
    /// A text editor is open on the label of a shape
    bool labelEditorOpen = false;
    /// The editor is on the label of a linear shape: centred, no alignment
    bool isLinearLabel = false;
};

/// A ShapeLook-like summary of shapes: fills count, shape flags, color, fill, width, lineStyle, corners, pathMode,
/// heads, opacity and (when every shape has a label) fontSize, textAlignment, textColor. Nothing else is set.
/// Count 0 gives every Mixed empty and every flag false.
StyleBarState summarize(const std::vector<const Shape*>& shapes);

/// The groups to show for a state, in display order. None for Hidden.
std::vector<StyleGroup> visibleGroups(const StyleBarState& state);

/// Sets state.groups = visibleGroups(state)
void finalizeGroups(StyleBarState& state);

/// The tool size whose entry of the thickness table is `width` (to within a rounding error), if any
std::optional<ToolSize> matchToolSize(double width, const std::array<double, Tool::toolSizes>& thickness);

/**
 * How many leading groups fit in `available` pixels. When some do not fit, the width of the overflow button (and the
 * spacing before it) is reserved. Returns groupWidths.size() when everything fits without the button; may return 0.
 */
size_t fittingGroupCount(const std::vector<int>& groupWidths, int spacing, int moreButtonWidth, int available);

}  // namespace xoj::stylebar
