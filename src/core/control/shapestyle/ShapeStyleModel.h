/*
 * Xournal++
 *
 * Pure logic behind the shape style row: edits, selection summary, visible groups and overflow
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <cstddef>   // for size_t
#include <cstdint>   // for uint8_t
#include <optional>  // for optional
#include <vector>    // for vector

#include "control/Tool.h"         // for Tool
#include "model/LineStyle.h"      // for LineStyle
#include "model/ShapeTypes.h"     // for ShapeKind, ShapeStyle, ShapeCorners, PathMode, ArrowHead
#include "model/TextAlignment.h"  // for TextAlignment
#include "util/Color.h"           // for Color

class Shape;
class Text;

namespace xoj::shapestyle {

/// The stroke colour and the style of a shape
struct ShapeLook {
    Color color;
    ShapeStyle style;

    bool operator==(const ShapeLook&) const = default;
};

/// A change requested from the row. Every field left as nullopt stays unchanged.
struct ShapeStyleEdit {
    /// Stroke colour; its alpha is forced to 255
    std::optional<Color> color;
    /// Engaged but empty removes the fill
    std::optional<std::optional<Color>> fill;
    /// Only the opacity (0-255) of the fill, keeping its colour. Ignored where there is no fill (the Shape tool
    /// stores it for the next fill). Applied after `fill`.
    std::optional<uint8_t> fillAlpha;
    std::optional<double> width;
    std::optional<LineStyle> lineStyle;
    /// Ignored unless the kind is Rectangle or Diamond
    std::optional<ShapeCorners> corners;
    /// Ignored unless the kind is Line or Arrow
    std::optional<PathMode> pathMode;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> startHead;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> endHead;
    /// Clamped to [0, 1]
    std::optional<double> opacity;
    /// The label's font size in points (a label only; the whole label, style runs included)
    std::optional<double> labelSize;
    /// Ignored unless the kind is closed (a linear shape's label is always centred)
    std::optional<TextAlignment::Value> labelAlignment;
    /// The label's colour, independent of the stroke colour; its alpha is forced to 255. Every kind.
    std::optional<Color> labelColor;

    /// Whether the edit changes a label (the rest of the edit then needs no label)
    bool touchesLabel() const { return labelSize || labelAlignment || labelColor; }
};

/// Applies the edit to the look of a shape of the given kind. Fields that do not apply to the kind are skipped.
/// The label fields are not part of the look: see applyLabelEdit.
ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const ShapeStyleEdit& edit);

/// Applies the label fields of the edit to a label (a copy: the shape's own label is replaced through
/// Shape::setLabel). Fields that do not apply to the kind are skipped. A size or colour edit covers the whole text,
/// style runs included.
void applyLabelEdit(ShapeKind kind, Text& label, const ShapeStyleEdit& edit);

/// The part of an edit the style row may apply to a selection. While a shape label is being edited the label fields
/// are dropped: the editor owns a copy of the label and writes it back when it ends, over any change made meanwhile.
ShapeStyleEdit allowedSelectionEdit(ShapeStyleEdit edit, bool labelEditorOpen);

/// nullopt = the shapes differ
template <class T>
using Mixed = std::optional<T>;

struct ShapeStyleSummary {
    size_t count = 0;
    bool allClosed = false;
    /// All Rectangle or Diamond
    bool allCornered = false;
    bool allLinear = false;
    bool showHeads = false;
    Mixed<Color> color;
    /// Outer nullopt = the fills differ; inner nullopt = none of them has a fill
    Mixed<std::optional<Color>> fill;
    Mixed<double> width;
    Mixed<LineStyle> lineStyle;
    Mixed<ShapeCorners> corners;
    Mixed<PathMode> pathMode;
    Mixed<ArrowHead> startHead;
    Mixed<ArrowHead> endHead;
    Mixed<double> opacity;
    /// Every shape has a label (and there is at least one shape). Only then the Text group applies. The values below
    /// are those of the labels' base font, colour and alignment, and are empty otherwise.
    bool hasLabel = false;
    Mixed<double> labelSize;
    Mixed<TextAlignment::Value> labelAlignment;
    Mixed<Color> labelColor;
};

/// Count 0 gives every Mixed empty and every flag false
ShapeStyleSummary summarize(const std::vector<const Shape*>& shapes);

/// Declaration order is the display order, and the priority order: the last groups collapse into the overflow menu
/// first. Add new groups before STYLE_GROUP_COUNT is updated, and in the position they take in the row.
enum class StyleGroup { Stroke, Fill, Width, LineStyle, Corners, Path, Heads, Text, Opacity, Order };

/// The number of groups: size every per-group array from it
constexpr size_t STYLE_GROUP_COUNT = static_cast<size_t>(StyleGroup::Order) + 1;

enum class RowMode { Hidden, Selection, Tool };

/**
 * The groups to show, in display order. None for Hidden, and for a Selection without shapes.
 * In Tool mode the summary comes from one synthetic look: the caller sets the flags from the tool kind, and clears
 * showHeads for a kind without arrow heads.
 */
std::vector<StyleGroup> visibleGroups(RowMode mode, const ShapeStyleSummary& summary);

/// The tool size whose entry of the Shape tool thickness table is `width` (to within a rounding error), if any
std::optional<ToolSize> matchToolSize(double width, const std::array<double, Tool::toolSizes>& thickness);

/**
 * How many leading groups fit in `available` pixels. When some do not fit, the width of the overflow button (and the
 * spacing before it) is reserved. Returns groupWidths.size() when everything fits without the button; may return 0.
 */
size_t fittingGroupCount(const std::vector<int>& groupWidths, int spacing, int moreButtonWidth, int available);

}  // namespace xoj::shapestyle
