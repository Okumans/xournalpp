#include "ShapeToolKind.h"

#include <array>  // for array

#include "util/i18n.h"  // for N_

namespace {
constexpr std::array<ShapeToolKindSpec, SHAPE_TOOL_KIND_COUNT> SPECS{{
        {ShapeToolKind::Rectangle, ShapeKind::Rectangle, ArrowHead::None, ArrowHead::None, "rectangle", N_("Rectangle"),
         "draw-rect", Action::TOOL_DRAW_RECTANGLE},
        {ShapeToolKind::Diamond, ShapeKind::Diamond, ArrowHead::None, ArrowHead::None, "diamond", N_("Diamond"),
         "draw-diamond", Action::TOOL_DRAW_DIAMOND},
        {ShapeToolKind::Ellipse, ShapeKind::Ellipse, ArrowHead::None, ArrowHead::None, "ellipse", N_("Ellipse"),
         "draw-ellipse", Action::TOOL_DRAW_ELLIPSE},
        {ShapeToolKind::Line, ShapeKind::Line, ArrowHead::None, ArrowHead::None, "line", N_("Line"), "draw-line",
         Action::TOOL_DRAW_LINE},
        {ShapeToolKind::Arrow, ShapeKind::Arrow, ArrowHead::None, ArrowHead::Arrow, "arrow", N_("Arrow"), "draw-arrow",
         Action::TOOL_DRAW_ARROW},
        {ShapeToolKind::DoubleArrow, ShapeKind::Arrow, ArrowHead::Arrow, ArrowHead::Arrow, "doubleArrow",
         N_("Double Arrow"), "draw-double-arrow", Action::TOOL_DRAW_DOUBLE_ARROW},
}};

constexpr bool verifySpecs() {
    for (size_t i = 0; i < SPECS.size(); ++i) {
        if (static_cast<size_t>(SPECS[i].kind) != i) {
            return false;
        }
    }
    return true;
}
static_assert(verifySpecs(), "SPECS must stay aligned 1:1 with ShapeToolKind order");
}  // namespace

const ShapeToolKindSpec& getShapeToolKindSpec(ShapeToolKind kind) {
    const auto idx = static_cast<size_t>(kind);
    return idx < SPECS.size() ? SPECS[idx] : SPECS[0];
}

std::optional<ShapeToolKind> shapeToolKindFromString(std::string_view name) {
    for (const auto& spec: SPECS) {
        if (spec.name == name) {
            return spec.kind;
        }
    }
    return std::nullopt;
}

std::optional<ShapeToolKind> shapeToolKindForDrawingType(DrawingType type) {
    switch (type) {
        case DRAWING_TYPE_LINE:
            return ShapeToolKind::Line;
        case DRAWING_TYPE_RECTANGLE:
            return ShapeToolKind::Rectangle;
        case DRAWING_TYPE_ELLIPSE:
            return ShapeToolKind::Ellipse;
        case DRAWING_TYPE_ARROW:
            return ShapeToolKind::Arrow;
        case DRAWING_TYPE_DOUBLE_ARROW:
            return ShapeToolKind::DoubleArrow;
        default:
            return std::nullopt;
    }
}
