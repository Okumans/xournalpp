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
#include <optional>  // for optional
#include <vector>    // for vector

#include "control/Tool.h"      // for Tool
#include "model/LineStyle.h"   // for LineStyle
#include "model/ShapeTypes.h"  // for ShapeKind, ShapeStyle, ShapeCorners, ArrowHead
#include "util/Color.h"        // for Color

class Shape;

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
    std::optional<double> width;
    std::optional<LineStyle> lineStyle;
    /// Ignored unless the kind is Rectangle or Diamond
    std::optional<ShapeCorners> corners;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> startHead;
    /// Ignored unless the kind is Line or Arrow
    std::optional<ArrowHead> endHead;
    /// Clamped to [0, 1]
    std::optional<double> opacity;
};

/// Applies the edit to the look of a shape of the given kind. Fields that do not apply to the kind are skipped.
ShapeLook applyEdit(ShapeKind kind, ShapeLook look, const ShapeStyleEdit& edit);

/// nullopt = the shapes differ
template <class T>
using Mixed = std::optional<T>;

struct ShapeStyleSummary {
    size_t count = 0;
    bool allClosed = false;
    /// All Rectangle or Diamond
    bool allCornered = false;
    bool allLinear = false;
    Mixed<Color> color;
    /// Outer nullopt = the fills differ; inner nullopt = none of them has a fill
    Mixed<std::optional<Color>> fill;
    Mixed<double> width;
    Mixed<LineStyle> lineStyle;
    Mixed<ShapeCorners> corners;
    Mixed<ArrowHead> startHead;
    Mixed<ArrowHead> endHead;
    Mixed<double> opacity;
};

/// Count 0 gives every Mixed empty and every flag false
ShapeStyleSummary summarize(const std::vector<const Shape*>& shapes);

/// Declaration order is the priority order: the last groups collapse into the overflow menu first
enum class StyleGroup { Stroke, Fill, Width, LineStyle, Corners, Heads, Opacity, Order };

enum class RowMode { Hidden, Selection, Tool };

/**
 * The groups to show, in display order.
 * In Tool mode the summary comes from one synthetic look: the caller sets the flags from the tool kind, and clears
 * allLinear for a kind without arrow heads.
 */
std::vector<StyleGroup> visibleGroups(RowMode mode, const ShapeStyleSummary& summary);

enum class WidthPreset { S, M, L };

/// S, M and L are the Shape tool thickness at TOOL_SIZE_FINE, TOOL_SIZE_MEDIUM and TOOL_SIZE_THICK
std::optional<WidthPreset> matchWidthPreset(double width, const std::array<double, Tool::toolSizes>& thickness);

/**
 * How many leading groups fit in `available` pixels. When some do not fit, the width of the overflow button (and the
 * spacing before it) is reserved. Returns groupWidths.size() when everything fits without the button; may return 0.
 */
size_t fittingGroupCount(const std::vector<int>& groupWidths, int spacing, int moreButtonWidth, int available);

}  // namespace xoj::shapestyle
