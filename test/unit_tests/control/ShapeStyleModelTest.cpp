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
#include <cstddef>   // for size_t
#include <limits>    // for numeric_limits
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <vector>    // for vector

#include <gtest/gtest.h>

#include "control/Tool.h"
#include "control/ToolEnums.h"
#include "control/stylebar/StyleBarModel.h"
#include "model/Font.h"
#include "model/Shape.h"
#include "model/ShapeLabelLayout.h"
#include "model/ShapeTypes.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "util/Color.h"

#include "ShapeLook.h"

using namespace xoj::stylebar;
using namespace xoj::test;
using G = StyleGroup;

namespace {
std::unique_ptr<Shape> closed(ShapeKind kind, ShapeStyle style = {}, Color color = Color(0xff112233)) {
    return Shape::makeClosed(kind, xoj::shape::Frame{{10, 10}, 40, 20, 0}, color, style);
}
std::unique_ptr<Shape> linear(ShapeKind kind, ShapeStyle style = {}) {
    return Shape::makeLinear(kind, {{0, 0}, {30, 10}}, Color(0xff112233), style);
}
std::unique_ptr<Text> labelText(const char* text = "label", double size = 12, Color color = Color(0xff445566),
                                TextAlignment::Value align = TextAlignment::CENTER) {
    auto t = std::make_unique<Text>();
    t->setFont(XojFont("Sans", size));
    t->setColor(color);
    t->setAlignment(align);
    t->setText(text);
    return t;
}
std::vector<const Shape*> ptrs(std::initializer_list<const Shape*> l) { return std::vector<const Shape*>(l); }
static std::vector<G> groupsFor(ContextKind kind, StyleBarState s) {
    s.kind = kind;
    s.canLink = false;
    if (kind == ContextKind::Tool) {
        s.showFont = s.showTextColor = s.showTextAlign = false;
    }
    if (kind == ContextKind::Selection && s.count == 0) {
        return {};
    }
    s.showStroke = true;
    if (s.allClosed) {
        s.fillMode = FillMode::ShapeColor;
    }
    s.showWidth = true;
    s.showLineStyle = true;
    s.showOpacity = true;
    s.canOrder = (kind == ContextKind::Selection);
    if (kind == ContextKind::Selection && s.hasLabel) {
        s.showFont = true;
        s.showTextColor = true;
        s.showTextAlign = s.allClosed;
    }
    return visibleGroups(s);
}

}  // namespace

TEST(ShapeStyleModel, ApplyEditSkipsInapplicableFields) {
    ShapeLook look{Color(0xff000000), ShapeStyle{}};
    StyleEdit edit;
    edit.corners = ShapeCorners::Sharp;
    edit.startHead = ArrowHead::Dot;
    edit.endHead = ArrowHead::Bar;

    EXPECT_EQ(applyEdit(ShapeKind::Ellipse, look, edit), look);
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.startHead, ArrowHead::None);
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit).style.corners, ShapeCorners::Sharp);
    EXPECT_EQ(applyEdit(ShapeKind::Diamond, look, edit).style.corners, ShapeCorners::Sharp);

    auto arrow = applyEdit(ShapeKind::Arrow, look, edit);
    EXPECT_EQ(arrow.style.startHead, ArrowHead::Dot);
    EXPECT_EQ(arrow.style.endHead, ArrowHead::Bar);
    EXPECT_EQ(arrow.style.corners, look.style.corners);
    EXPECT_EQ(applyEdit(ShapeKind::Line, look, edit).style.endHead, ArrowHead::Bar);

    StyleEdit pathEdit;
    pathEdit.pathMode = PathMode::Sharp;
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, pathEdit).style.pathMode, PathMode::Curved);
    EXPECT_EQ(applyEdit(ShapeKind::Ellipse, look, pathEdit).style.pathMode, PathMode::Curved);
    EXPECT_EQ(applyEdit(ShapeKind::Diamond, look, pathEdit).style.pathMode, PathMode::Curved);
    EXPECT_EQ(applyEdit(ShapeKind::Line, look, pathEdit).style.pathMode, PathMode::Sharp);
    EXPECT_EQ(applyEdit(ShapeKind::Arrow, look, pathEdit).style.pathMode, PathMode::Sharp);
}

TEST(ShapeStyleModel, ApplyEditForcesOpaqueStrokeAndClampsOpacity) {
    ShapeLook look{Color(0xff000000), ShapeStyle{}};
    StyleEdit edit;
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
    StyleEdit edit;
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

    StyleEdit remove;
    remove.fill = std::optional<Color>{};
    EXPECT_FALSE(applyEdit(ShapeKind::Rectangle, look, remove).style.fill.has_value());

    StyleEdit set;
    set.fill = Color(0x0000ff80);
    ShapeLook out = applyEdit(ShapeKind::Rectangle, ShapeLook{Color(0xff000000), ShapeStyle{}}, set);
    ASSERT_TRUE(out.style.fill.has_value());
    EXPECT_EQ(*out.style.fill, Color(0x0000ff80));

    StyleEdit width;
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
    StyleBarState s = summarize(ptrs({a.get(), b.get()}));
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
    StyleBarState re = summarize(ptrs({a.get(), e.get()}));
    EXPECT_TRUE(re.allClosed);
    EXPECT_FALSE(re.allCornered);

    auto arrow = linear(ShapeKind::Arrow);
    StyleBarState ra = summarize(ptrs({a.get(), arrow.get()}));
    EXPECT_FALSE(ra.allClosed);
    EXPECT_FALSE(ra.allLinear);
    EXPECT_FALSE(ra.showHeads);

    ShapeStyle sharpStyle;
    sharpStyle.pathMode = PathMode::Sharp;
    auto lineSharp = linear(ShapeKind::Line, sharpStyle);
    StyleBarState uniformCurved = summarize(ptrs({arrow.get()}));
    EXPECT_TRUE(uniformCurved.allLinear);
    EXPECT_TRUE(uniformCurved.showHeads);
    EXPECT_EQ(uniformCurved.pathMode, PathMode::Curved);
    StyleBarState uniformSharp = summarize(ptrs({lineSharp.get()}));
    EXPECT_EQ(uniformSharp.pathMode, PathMode::Sharp);
    StyleBarState mixedPath = summarize(ptrs({arrow.get(), lineSharp.get()}));
    EXPECT_TRUE(mixedPath.allLinear);
    EXPECT_TRUE(mixedPath.showHeads);
    EXPECT_FALSE(mixedPath.pathMode.has_value());

    StyleBarState none = summarize({});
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
    StyleBarState uniformNone = summarize(ptrs({a.get(), b.get()}));
    ASSERT_TRUE(uniformNone.fill.has_value());
    EXPECT_FALSE(uniformNone.fill->has_value());

    auto c = closed(ShapeKind::Ellipse, filled);
    StyleBarState mixed = summarize(ptrs({a.get(), c.get()}));
    EXPECT_FALSE(mixed.fill.has_value());
}

TEST(ShapeStyleModel, VisibleGroupsPerContext) {
    auto r1 = closed(ShapeKind::Rectangle);
    auto r2 = closed(ShapeKind::Diamond);
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({r1.get(), r2.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Opacity, G::Order}));

    auto a1 = linear(ShapeKind::Arrow);
    auto a2 = linear(ShapeKind::Line);
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({a1.get(), a2.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Path, G::Heads, G::Opacity, G::Order}));

    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({r1.get(), a1.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Opacity, G::Order}));

    auto e = closed(ShapeKind::Ellipse);
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({e.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Opacity, G::Order}));

    EXPECT_EQ(groupsFor(ContextKind::Tool, summarize(ptrs({a1.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Path, G::Heads, G::Opacity}));
    EXPECT_EQ(groupsFor(ContextKind::Tool, summarize(ptrs({r1.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Opacity}));

    // The controller clears showHeads for a Line tool: it shows Path without Heads
    StyleBarState line = summarize(ptrs({a2.get()}));
    line.showHeads = false;
    EXPECT_EQ(groupsFor(ContextKind::Tool, line),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Path, G::Opacity}));

    EXPECT_TRUE(groupsFor(ContextKind::Hidden, summarize(ptrs({r1.get()}))).empty());

    // A selection without shapes has no row; the Shape tool's synthetic look (count 1) always has one
    EXPECT_TRUE(groupsFor(ContextKind::Selection, summarize({})).empty());
    EXPECT_FALSE(groupsFor(ContextKind::Tool, summarize(ptrs({r1.get()}))).empty());
}

TEST(ShapeStyleModel, MatchToolSize) {
    std::array<double, Tool::toolSizes> t{0.15, 0.85, 1.41, 2.26, 5.67};
    // Every table value maps to its own size, the five of them
    for (int i = TOOL_SIZE_VERY_FINE; i <= TOOL_SIZE_VERY_THICK; ++i) {
        EXPECT_EQ(matchToolSize(t[static_cast<size_t>(i)], t), static_cast<ToolSize>(i));
    }
    EXPECT_EQ(matchToolSize(t[TOOL_SIZE_MEDIUM] + 1e-7, t), TOOL_SIZE_MEDIUM);
    EXPECT_EQ(matchToolSize(t[TOOL_SIZE_MEDIUM] + 1e-3, t), std::nullopt);
    EXPECT_EQ(matchToolSize(3.0, t), std::nullopt);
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

TEST(ShapeStyleModel, TextGroupOnlyWhenAllLabelled) {
    auto a = closed(ShapeKind::Rectangle);
    auto b = closed(ShapeKind::Ellipse);
    auto arrow = linear(ShapeKind::Arrow);
    const std::vector<G> bare = {G::Stroke, G::Fill, G::Width, G::LineStyle, G::Opacity, G::Order};

    // No label: no Text group
    EXPECT_FALSE(summarize(ptrs({a.get()})).hasLabel);
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({b.get()}))), bare);

    a->setLabel(labelText());
    EXPECT_TRUE(summarize(ptrs({a.get()})).hasLabel);
    // After Heads (none here) and before Opacity
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({a.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Font, G::TextColor,
                              G::TextAlign, G::Opacity, G::Order}));

    // One shape without a label hides it
    EXPECT_FALSE(summarize(ptrs({a.get(), b.get()})).hasLabel);
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({a.get(), b.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Opacity, G::Order}));
    b->setLabel(labelText());
    EXPECT_TRUE(summarize(ptrs({a.get(), b.get()})).hasLabel);

    // A linear shape has the group too, and sits after Heads
    arrow->setLabel(labelText());
    EXPECT_EQ(groupsFor(ContextKind::Selection, summarize(ptrs({arrow.get()}))),
              (std::vector<G>{G::Stroke, G::Width, G::LineStyle, G::Path, G::Heads, G::Font, G::TextColor, G::Opacity,
                              G::Order}));
    StyleBarState mixed = summarize(ptrs({a.get(), arrow.get()}));
    EXPECT_TRUE(mixed.hasLabel);
    EXPECT_FALSE(mixed.allClosed);

    // Never in Tool mode, and never without a selection
    EXPECT_EQ(groupsFor(ContextKind::Tool, summarize(ptrs({a.get()}))),
              (std::vector<G>{G::Stroke, G::Fill, G::Width, G::LineStyle, G::Corners, G::Opacity}));
    EXPECT_TRUE(groupsFor(ContextKind::Selection, summarize({})).empty());
    EXPECT_FALSE(summarize({}).hasLabel);

    // An emptied label is no label
    a->setLabel(nullptr);
    EXPECT_FALSE(summarize(ptrs({a.get()})).hasLabel);
}

TEST(ShapeStyleModel, TextGroupIsAfterHeadsAndBeforeOpacityInTheEnum) {
    EXPECT_LT(static_cast<int>(G::Corners), static_cast<int>(G::Path));
    EXPECT_LT(static_cast<int>(G::Path), static_cast<int>(G::Heads));
    EXPECT_LT(static_cast<int>(G::Heads), static_cast<int>(G::Font));
    EXPECT_LT(static_cast<int>(G::Font), static_cast<int>(G::TextColor));
    EXPECT_LT(static_cast<int>(G::TextColor), static_cast<int>(G::TextAlign));
    EXPECT_LT(static_cast<int>(G::TextAlign), static_cast<int>(G::Opacity));
    EXPECT_EQ(STYLE_GROUP_COUNT, static_cast<size_t>(G::Order) + 1);
    EXPECT_EQ(STYLE_GROUP_COUNT, 16U);
}

TEST(ShapeStyleModel, SummarizeLabelValuesUniformAndMixed) {
    auto a = closed(ShapeKind::Rectangle);
    auto b = closed(ShapeKind::Rectangle);
    a->setLabel(labelText("a", 12, Color(0xff112233), TextAlignment::LEFT));
    b->setLabel(labelText("b", 12, Color(0xff112233), TextAlignment::LEFT));
    StyleBarState same = summarize(ptrs({a.get(), b.get()}));
    ASSERT_TRUE(same.fontSize.has_value());
    EXPECT_DOUBLE_EQ(*same.fontSize, 12);
    ASSERT_TRUE(same.textAlignment.has_value());
    EXPECT_EQ(*same.textAlignment, TextAlignment::LEFT);
    ASSERT_TRUE(same.textColor.has_value());
    EXPECT_EQ(*same.textColor, Color(0xff112233));

    b->setLabel(labelText("b", 20, Color(0xff00ff00), TextAlignment::RIGHT));
    StyleBarState mixed = summarize(ptrs({a.get(), b.get()}));
    EXPECT_TRUE(mixed.hasLabel);
    EXPECT_FALSE(mixed.fontSize.has_value());
    EXPECT_FALSE(mixed.textAlignment.has_value());
    EXPECT_FALSE(mixed.textColor.has_value());

    // The label colour is read from the label, not from the stroke
    EXPECT_EQ(*mixed.color, Color(0xff112233));
    a->setColor(Color(0xffaaaaaa));
    EXPECT_EQ(*summarize(ptrs({a.get()})).textColor, Color(0xff112233));
}

TEST(ShapeStyleModel, AnOpenLabelEditorDropsTheLabelFields) {
    // The guard of SelectionStyleProvider::apply. The app cannot reach it (opening a label editor clears the
    // selection, selecting ends the editor), so it is pinned down here.
    StyleEdit edit;
    edit.width = 3;
    edit.color = Color(0xff00ff00);
    edit.fontSize = 24;
    edit.textAlignment = TextAlignment::RIGHT;
    edit.textColor = Color(0xffff0000);

    const StyleEdit open = allowedSelectionEdit(edit, true);
    EXPECT_FALSE(open.fontSize || open.textAlignment || open.textColor);
    EXPECT_EQ(open.width, 3) << "the rest of the edit still applies";
    EXPECT_EQ(open.color, Color(0xff00ff00));

    const StyleEdit closed = allowedSelectionEdit(edit, false);
    EXPECT_EQ(closed.fontSize, 24);
    EXPECT_EQ(closed.textAlignment, TextAlignment::RIGHT);
    EXPECT_EQ(closed.textColor, Color(0xffff0000));
}

TEST(ShapeStyleModel, ApplyLabelEdit) {
    auto text = labelText("hello", 12, Color(0xff112233), TextAlignment::CENTER);
    StyleEdit edit;
    edit.fontSize = 24;
    edit.textAlignment = TextAlignment::RIGHT;
    edit.textColor = Color(0x80ff0000);
    applyLabelEdit(ShapeKind::Rectangle, *text, edit);
    EXPECT_DOUBLE_EQ(text->getFontSize(), 24);
    EXPECT_EQ(text->getAlign(), TextAlignment::RIGHT);
    EXPECT_EQ(text->getColor(), Color(0xffff0000));  // opaque

    // A linear shape keeps its alignment (always centred); the size and the colour apply
    auto linearText = labelText("hello", 12, Color(0xff112233), TextAlignment::CENTER);
    applyLabelEdit(ShapeKind::Arrow, *linearText, edit);
    EXPECT_DOUBLE_EQ(linearText->getFontSize(), 24);
    EXPECT_EQ(linearText->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(linearText->getColor(), Color(0xffff0000));

    // Absurd sizes are ignored or clamped
    auto t = labelText();
    StyleEdit bad;
    bad.fontSize = std::numeric_limits<double>::quiet_NaN();
    applyLabelEdit(ShapeKind::Rectangle, *t, bad);
    EXPECT_DOUBLE_EQ(t->getFontSize(), 12);
    bad.fontSize = -3;
    applyLabelEdit(ShapeKind::Rectangle, *t, bad);
    EXPECT_DOUBLE_EQ(t->getFontSize(), 12);
    bad.fontSize = 1e9;
    applyLabelEdit(ShapeKind::Rectangle, *t, bad);
    EXPECT_DOUBLE_EQ(t->getFontSize(), xoj::shape::MAX_LABEL_FONT_SIZE);
}

TEST(ShapeStyleModel, ApplyLabelEditCoversStyleRuns) {
    auto text = labelText("hello world", 12, Color(0xff112233));
    text->setFontSize(0, 5, 30);                    // a run with its own size
    text->setColorRange(6, 11, Color(0xff00ff00));  // and one with its own colour
    text->setBold(6, 11, true);                     // "world" is bold too
    ASSERT_FALSE(text->getStyleRuns().empty());
    ASSERT_TRUE(Text::isBold(text->getFontAtByteOffset(8)));

    StyleEdit edit;
    edit.fontSize = 18;
    edit.textColor = Color(0xffff0000);
    applyLabelEdit(ShapeKind::Ellipse, *text, edit);
    EXPECT_DOUBLE_EQ(text->getFontSize(), 18);
    EXPECT_DOUBLE_EQ(text->getFontAtByteOffset(2).getSize(), 18);
    EXPECT_DOUBLE_EQ(text->getFontAtByteOffset(8).getSize(), 18);
    EXPECT_EQ(text->getColorAtByteOffset(8), Color(0xffff0000));
    // Sizes and colours are flattened, but a bold run survives a size change (it lives in the run's font name)
    EXPECT_TRUE(Text::isBold(text->getFontAtByteOffset(8))) << text->serializeStyleRuns();
    EXPECT_FALSE(Text::isBold(text->getFontAtByteOffset(2))) << text->serializeStyleRuns();
}

TEST(ShapeStyleModel, ApplyEditDoesNotTouchTheLabelOrItsColourFromTheStroke) {
    // The stroke colour and the label colour are independent: applyEdit works on the look only
    ShapeLook look{Color(0xff000000), ShapeStyle{}};
    StyleEdit edit;
    edit.textColor = Color(0xffff0000);
    edit.fontSize = 30;
    EXPECT_EQ(applyEdit(ShapeKind::Rectangle, look, edit), look);
    StyleEdit stroke;
    stroke.color = Color(0xff00ff00);
    const auto shape = makeShape(ShapeKind::Rectangle, look);
    shape->setLabel(labelText());
    applyEditTo(*shape, stroke);
    EXPECT_EQ(shape->getColor(), Color(0xff00ff00));
    EXPECT_EQ(shape->getLabel()->getColor(), Color(0xff445566));
}
