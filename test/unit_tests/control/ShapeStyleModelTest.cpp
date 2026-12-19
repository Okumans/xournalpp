/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Pure logic behind the shape style row
 *
 * @license GNU GPLv2 or later
 */

#include <array>     // for array
#include <limits>    // for numeric_limits
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <vector>    // for vector

#include <gtest/gtest.h>

#include "control/Tool.h"
#include "control/ToolEnums.h"
#include "control/shapestyle/ShapeStyleModel.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"

using namespace xoj::shapestyle;
using G = StyleGroup;

namespace {
std::unique_ptr<Shape> closed(ShapeKind kind, ShapeStyle style = {}, Color color = Color(0xff112233)) {
    return Shape::makeClosed(kind, xoj::shape::Frame{{10, 10}, 40, 20, 0}, color, style);
}
std::unique_ptr<Shape> linear(ShapeKind kind, ShapeStyle style = {}) {
    return Shape::makeLinear(kind, {{0, 0}, {30, 10}}, Color(0xff112233), style);
}
std::vector<const Shape*> ptrs(std::initializer_list<const Shape*> l) { return std::vector<const Shape*>(l); }
}  // namespace

TEST(ShapeStyleModel, ApplyEditSkipsInapplicableFields) {
    ShapeLook look{Color(0xff000000), ShapeStyle{}};
    ShapeStyleEdit edit;
    edit.corners = ShapeCorners::Sharp;
    edit.startHead = ArrowHead::Dot;
    edit.endHead = ArrowHead::Bar;

    EXPECT_EQ(applyEdit(ShapeKind::Ellipse, look, edit), look);
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.startHead, ArrowHead::None);
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.corners, ShapeCorners::Sharp);
    EXPECT_EQ(applyEdit(ShapeKind::Diamond, look, edit).style.corners, ShapeCorners::Sharp);

    ShapeLook arrow = applyEdit(ShapeKind::Arrow, look, edit);
    EXPECT_EQ(arrow.style.startHead, ArrowHead::Dot);
    EXPECT_EQ(arrow.style.endHead, ArrowHead::Bar);
    EXPECT_EQ(arrow.style.corners, look.style.corners);
    EXPECT_EQ(applyEdit(ShapeKind::Line, look, edit).style.endHead, ArrowHead::Bar);
}

TEST(ShapeStyleModel, ApplyEditForcesOpaqueStrokeAndClampsOpacity) {
    ShapeLook look{Color(0xff000000), ShapeStyle{}};
    ShapeStyleEdit edit;
    edit.color = Color(0x80ff0000);
    edit.opacity = 1.7;
    ShapeLook out = applyEdit(ShapeKind::Rectangle, look, edit);
    EXPECT_EQ(out.color.alpha, 255);
    EXPECT_EQ(out.color.red, 255);
    EXPECT_EQ(out.style.opacity, 1.0);

    edit.opacity = -3.0;
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.opacity, 0.0);
}

TEST(ShapeStyleModel, ApplyEditIgnoresInvalidWidth) {
    ShapeStyle style;
    style.width = 2.0;
    ShapeLook look{Color(0xff000000), style};
    ShapeStyleEdit edit;
    for (double bad: {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                      -std::numeric_limits<double>::infinity()}) {
        edit.width = bad;
        EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit), look) << bad;
    }
    edit.width = 4.0;
    EXPECT_DOUBLE_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.width, 4.0);
}

TEST(ShapeStyleModel, ApplyEditRemovesAndSetsFill) {
    ShapeStyle style;
    style.fill = Color(0x80112233);
    ShapeLook look{Color(0xff000000), style};

    ShapeStyleEdit remove;
    remove.fill = std::optional<Color>{};
    EXPECT_FALSE(applyEdit(ShapeKind::Rectangle, look, remove).style.fill.has_value());

    ShapeStyleEdit set;
    set.fill = Color(0x0000ff80);
    ShapeLook out = applyEdit(ShapeKind::Rectangle, ShapeLook{Color(0xff000000), ShapeStyle{}}, set);
    ASSERT_TRUE(out.style.fill.has_value());
    EXPECT_EQ(*out.style.fill, Color(0x0000ff80));

    ShapeStyleEdit width;
    width.width = 5.0;
    ShapeLook w = applyEdit(ShapeKind::Rectangle, look, width);
    EXPECT_EQ(w.style.width, 5.0);
    EXPECT_EQ(w.style.fill, look.style.fill);
}

TEST(ShapeStyleModel, SummarizeUniformAndMixed) {
    ShapeStyle thin, thick;
    thick.width = 6.0;
    auto a = closed(ShapeKind::Rectangle, thin);
    auto b = closed(ShapeKind::Rectangle, thick);
    ShapeStyleSummary s = summarize(ptrs({a.get(), b.get()}));
    EXPECT_EQ(s.count, 2U);
    EXPECT_FALSE(s.width.has_value());
    ASSERT_TRUE(s.color.has_value());
    EXPECT_EQ(*s.color, Color(0xff112233));
    ASSERT_TRUE(s.opacity.has_value());
    EXPECT_EQ(*s.opacity, 1.0);
    EXPECT_TRUE(s.allClosed);
    EXPECT_TRUE(s.allCornered);
    EXPECT_FALSE(s.allLinear);

    auto e = closed(ShapeKind::Ellipse);
    ShapeStyleSummary re = summarize(ptrs({a.get(), e.get()}));
    EXPECT_TRUE(re.allClosed);
    EXPECT_FALSE(re.allCornered);

    auto arrow = linear(ShapeKind::Arrow);
    ShapeStyleSummary ra = summarize(ptrs({a.get(), arrow.get()}));
    EXPECT_FALSE(ra.allClosed);
    EXPECT_FALSE(ra.allLinear);

    ShapeStyleSummary none = summarize({});
    EXPECT_EQ(none.count, 0U);
    EXPECT_FALSE(none.color.has_value());
    EXPECT_FALSE(none.fill.has_value());
    EXPECT_FALSE(none.allClosed);
    EXPECT_FALSE(none.allCornered);
    EXPECT_FALSE(none.allLinear);
}

TEST(ShapeStyleModel, SummarizeFillMixedVersusUniformNone) {
    ShapeStyle filled;
    filled.fill = Color(0x80ff0000);
    auto a = closed(ShapeKind::Rectangle);
    auto b = closed(ShapeKind::Ellipse);
    ShapeStyleSummary uniformNone = summarize(ptrs({a.get(), b.get()}));
    ASSERT_TRUE(uniformNone.fill.has_value());
    EXPECT_FALSE(uniformNone.fill->has_value());

    auto c = closed(ShapeKind::Ellipse, filled);
    ShapeStyleSummary mixed = summarize(ptrs({a.get(), c.get()}));
    EXPECT_FALSE(mixed.fill.has_value());
}

TEST(ShapeStyleModel, VisibleGroupsPerContext) {
    auto r1 = closed(ShapeKind::Rectangle);
    auto r2 = closed(ShapeKind::Diamond);
    EXPECT_EQ(visibleGroups(RowMode::Selection, summarize(ptrs({r1.get(), r2.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Opacity, G::Order}));

    auto a1 = linear(ShapeKind::Arrow);
    auto a2 = linear(ShapeKind::Line);
    EXPECT_EQ(visibleGroups(RowMode::Selection, summarize(ptrs({a1.get(), a2.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Heads, G::Opacity, G::Order}));

    EXPECT_EQ(visibleGroups(RowMode::Selection, summarize(ptrs({r1.get(), a1.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Opacity, G::Order}));

    auto e = closed(ShapeKind::Ellipse);
    EXPECT_EQ(visibleGroups(RowMode::Selection, summarize(ptrs({e.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Opacity, G::Order}));

    EXPECT_EQ(visibleGroups(RowMode::Tool, summarize(ptrs({a1.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Heads, G::Opacity}));
    EXPECT_EQ(visibleGroups(RowMode::Tool, summarize(ptrs({r1.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Opacity}));

    // The controller clears the linear flag for a Line tool: it has no heads
    ShapeStyleSummary line = summarize(ptrs({a2.get()}));
    line.allLinear = false;
    EXPECT_EQ(visibleGroups(RowMode::Tool, line), (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Opacity}));

    EXPECT_TRUE(visibleGroups(RowMode::Hidden, summarize(ptrs({r1.get()}))).empty());

    // A selection without shapes has no row; the Shape tool's synthetic look (count 1) always has one
    EXPECT_TRUE(visibleGroups(RowMode::Selection, summarize({})).empty());
    EXPECT_FALSE(visibleGroups(RowMode::Tool, summarize(ptrs({r1.get()}))).empty());
}

TEST(ShapeStyleModel, WidthPresetMatching) {
    std::array<double, Tool::toolSizes> t{0.15, 0.85, 1.41, 2.26, 5.67};
    // S / M / L are the FINE / MEDIUM / THICK slots
    EXPECT_EQ(matchWidthPreset(t[TOOL_SIZE_FINE], t), WidthPreset::S);
    EXPECT_EQ(matchWidthPreset(t[TOOL_SIZE_MEDIUM], t), WidthPreset::M);
    EXPECT_EQ(matchWidthPreset(t[TOOL_SIZE_THICK], t), WidthPreset::L);
    EXPECT_EQ(matchWidthPreset(t[TOOL_SIZE_MEDIUM] + 1e-7, t), WidthPreset::M);
    EXPECT_EQ(matchWidthPreset(t[TOOL_SIZE_MEDIUM] + 1e-3, t), std::nullopt);
    EXPECT_EQ(matchWidthPreset(3.0, t), std::nullopt);
}

TEST(ShapeStyleModel, FittingGroupCount) {
    const std::vector<int> w{40, 40, 40};
    EXPECT_EQ(fittingGroupCount(w, 4, 30, 128), 3U);
    EXPECT_EQ(fittingGroupCount(w, 4, 30, 127), 2U);
    EXPECT_EQ(fittingGroupCount(w, 4, 30, 117), 1U);
    EXPECT_EQ(fittingGroupCount(w, 4, 30, 33), 0U);
    EXPECT_EQ(fittingGroupCount(w, 4, 30, 10), 0U);
    EXPECT_EQ(fittingGroupCount({}, 4, 30, 0), 0U);
}
