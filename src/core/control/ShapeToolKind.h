/*
 * Xournal++
 *
 * The kinds of shape the Shape tool draws
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <cstdint>      // for uint8_t
#include <optional>     // for optional
#include <string_view>  // for string_view

#include "control/ToolEnums.h"  // for DrawingType
#include "enums/Action.enum.h"  // for Action
#include "model/ShapeTypes.h"   // for ShapeKind, ArrowHead

/// What the Shape tool draws next. Differs from ShapeKind: a double arrow is an Arrow shape with a start head.
enum class ShapeToolKind : uint8_t { Rectangle, Diamond, Ellipse, Line, Arrow, DoubleArrow };

struct ShapeToolKindSpec {
    ShapeToolKind kind;
    ShapeKind shape;
    ArrowHead start;
    ArrowHead end;
    /// Settings name
    std::string_view name;
    /// Untranslated display name (N_), translate with _()
    const char* label;
    /// Icon name, without the "xopp-" prefix (see IconNameHelper)
    const char* icon;
    /// The boolean action selecting the Shape tool with this kind
    Action action;
};

constexpr std::size_t SHAPE_TOOL_KIND_COUNT = 6;

const ShapeToolKindSpec& getShapeToolKindSpec(ShapeToolKind kind);
std::optional<ShapeToolKind> shapeToolKindFromString(std::string_view name);

/// The Shape tool kind replacing a former pen/highlighter shape drawing type (line, rectangle, ellipse, arrows), for
/// migrating old settings. nullopt for the pen modes that stay (default, spline, coordinate system, recogniser).
std::optional<ShapeToolKind> shapeToolKindForDrawingType(DrawingType type);
