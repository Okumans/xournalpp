/*
 * Xournal++
 *
 * Value types describing a live shape
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>    // for clamp
#include <cmath>        // for isnan
#include <cstddef>      // for size_t
#include <cstdint>      // for uint8_t, uint64_t
#include <optional>     // for optional
#include <string_view>  // for string_view

#include "util/Color.h"  // for Color
#include "util/Point.h"  // for Point

#include "LineStyle.h"  // for LineStyle

/// A new kind goes before COUNT, which is not a kind: it sizes the tables indexed by kind, so that a kind without a
/// table entry fails to build (see SHAPE_TABLE in ElementInteraction.cpp and kKinds in ShapeTypes.cpp)
enum class ShapeKind : uint8_t { Rectangle, Diamond, Ellipse, Line, Arrow, COUNT };
/// The number of ShapeKinds: tables indexed by kind have this size
constexpr std::size_t SHAPE_KIND_COUNT = static_cast<std::size_t>(ShapeKind::COUNT);
enum class ShapeCorners : uint8_t { Sharp, Round };
enum class PathMode : uint8_t { Sharp, Curved };
enum class ArrowHead : uint8_t { None, Arrow, Triangle, Dot, Bar };

/// 0 = unassigned
using ShapeId = uint64_t;

/// The two ends of a linear shape
enum class ShapeEnd : uint8_t { Start, End };

/// What one end of a linear shape is bound to. A binding is stored on the arrow or line, by the id of its target (a
/// closed shape or Text on the same layer): the target holds no reverse list. The id is resolved whenever it is used,
/// so a target that is gone (deleted, on another layer) leaves the binding dormant, not dangling.
struct ShapeBinding {
    ShapeId target = 0;  ///< 0 = unbound
    /// Normalized local perimeter anchor in the target's unrotated frame (relative to centre, divided by half-extents).
    /// std::nullopt preserves dynamic center-aimed binding.
    std::optional<xoj::util::Point<double>> anchor;

    bool operator==(const ShapeBinding&) const = default;
};

struct ShapeStyle {
    double width = 1.41;
    LineStyle lineStyle{};
    /// nullopt = no fill; the alpha channel is the fill opacity
    std::optional<Color> fill;
    ShapeCorners corners = ShapeCorners::Round;
    ArrowHead startHead = ArrowHead::None;
    ArrowHead endHead = ArrowHead::None;
    PathMode pathMode = PathMode::Curved;
    /// Whole-shape opacity (outline, fill and heads together), in [0, 1]
    double opacity = 1.0;

    bool operator==(const ShapeStyle&) const = default;
};

/// Brings an opacity read from a file or the clipboard into [0, 1]. NaN counts as opaque.
inline double clampShapeOpacity(double opacity) { return std::isnan(opacity) ? 1.0 : std::clamp(opacity, 0.0, 1.0); }

constexpr bool isClosedKind(ShapeKind k) {
    return k == ShapeKind::Rectangle || k == ShapeKind::Diamond || k == ShapeKind::Ellipse;
}

std::string_view toString(ShapeKind);
std::optional<ShapeKind> shapeKindFromString(std::string_view);
std::string_view toString(ShapeCorners);
std::optional<ShapeCorners> shapeCornersFromString(std::string_view);
std::string_view toString(PathMode);
std::optional<PathMode> pathModeFromString(std::string_view);
std::string_view toString(ArrowHead);
std::optional<ArrowHead> arrowHeadFromString(std::string_view);

/// Random non-zero 64-bit id
ShapeId newShapeId();
