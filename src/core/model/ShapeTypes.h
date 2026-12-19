/*
 * Xournal++
 *
 * Value types describing a live shape
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>      // for uint8_t, uint64_t
#include <optional>     // for optional
#include <string_view>  // for string_view

#include "util/Color.h"  // for Color

#include "LineStyle.h"  // for LineStyle

enum class ShapeKind : uint8_t { Rectangle, Diamond, Ellipse, Line, Arrow };
enum class ShapeCorners : uint8_t { Sharp, Round };
enum class ArrowHead : uint8_t { None, Arrow, Triangle, Dot, Bar };

/// 0 = unassigned
using ShapeId = uint64_t;

struct ShapeStyle {
    double width = 1.41;
    LineStyle lineStyle{};
    /// nullopt = no fill; the alpha channel is the fill opacity
    std::optional<Color> fill;
    ShapeCorners corners = ShapeCorners::Round;
    ArrowHead startHead = ArrowHead::None;
    ArrowHead endHead = ArrowHead::None;

    bool operator==(const ShapeStyle&) const = default;
};

constexpr bool isClosedKind(ShapeKind k) {
    return k == ShapeKind::Rectangle || k == ShapeKind::Diamond || k == ShapeKind::Ellipse;
}

std::string_view toString(ShapeKind);
std::optional<ShapeKind> shapeKindFromString(std::string_view);
std::string_view toString(ShapeCorners);
std::optional<ShapeCorners> shapeCornersFromString(std::string_view);
std::string_view toString(ArrowHead);
std::optional<ArrowHead> arrowHeadFromString(std::string_view);

/// Random non-zero 64-bit id
ShapeId newShapeId();
