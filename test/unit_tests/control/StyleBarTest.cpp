/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * Unit tests for xoj::stylebar (model, providers, controller, TOOL_TEXT defaults, single-undo text formatting)
 *
 * @license GNU GPLv2 or later
 */

#include <memory>    // for unique_ptr, make_unique, make_shared
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/Control.h"
#include "control/ShapeToolKind.h"
#include "control/ToolEnums.h"
#include "control/ToolHandler.h"
#include "control/settings/Settings.h"
#include "control/stylebar/SelectionStyleProvider.h"
#include "control/stylebar/StyleBarController.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/stylebar/StyleBarProvider.h"
#include "control/stylebar/TextEditorStyleProvider.h"
#include "control/stylebar/ToolStyleProvider.h"
#include "control/tools/EditSelectionContents.h"
#include "gui/GladeSearchpath.h"
#include "gui/WindowToolUi.h"
#include "model/Element.h"
#include "model/Font.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/LinkTarget.h"
#include "model/PageRef.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/ShapeTypes.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/TextAlignment.h"
#include "model/XojPage.h"
#include "undo/UndoAction.h"
#include "util/Color.h"
#include "util/Rectangle.h"

#include "DocumentEdit.h"
#include "filesystem.h"

using namespace xoj::stylebar;

namespace {

class StyleBarTest: public ::testing::Test {
protected:
    void SetUp() override {
        GladeSearchpath paths;
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        control = std::make_unique<Control>(nullptr, &paths);
        page = std::make_shared<XojPage>(595.0, 842.0);
        layer = page->getSelectedLayer();
    }

    static std::unique_ptr<Shape> makeRect(Color color = Color(0xff000000U), ShapeStyle style = {}) {
        return Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 80, 40, 0}, color, style);
    }

    static std::unique_ptr<Shape> makeLine(Color color = Color(0xff000000U), ShapeStyle style = {}) {
        return Shape::makeLinear(ShapeKind::Line, {{10, 10}, {100, 50}}, color, style);
    }

    static std::unique_ptr<Shape> makeArrow(Color color = Color(0xff000000U), ShapeStyle style = {}) {
        style.endHead = ArrowHead::Arrow;
        return Shape::makeLinear(ShapeKind::Arrow, {{10, 10}, {100, 50}}, color, style);
    }

    static std::unique_ptr<Stroke> makeStroke(StrokeTool tool = StrokeTool::PEN, Color color = Color(0xff000000U),
                                              double width = 1.41, int fill = -1) {
        auto s = std::make_unique<Stroke>();
        s->setToolType(tool);
        s->setColor(color);
        s->setWidth(width);
        s->setFill(fill);
        s->addPoint(Point(10, 10));
        s->addPoint(Point(60, 40));
        return s;
    }

    static std::unique_ptr<Text> makeText(const std::string& content, const XojFont& font = XojFont("Sans", 12),
                                          Color color = Color(0xff000000U),
                                          TextAlignment::Value align = TextAlignment::LEFT, bool justify = false) {
        auto t = std::make_unique<Text>();
        t->setText(content);
        t->setFont(font);
        t->setColor(color);
        t->setAlignment(align);
        t->setJustify(justify);
        return t;
    }

    std::unique_ptr<EditSelectionContents> select(std::vector<std::unique_ptr<Element>> elements) {
        auto contents = std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>{0, 0, 200, 200},
                                                                xoj::util::Rectangle<double>{0, 0, 200, 200}, page,
                                                                layer, nullptr);
        std::vector<SelectedElement> selected;
        for (auto& e: elements) {
            selected.push_back({e.get(), static_cast<Element::Index>(layer->getElements().size())});
            layer->addElement(xoj::test::writeTo(*layer), std::move(e));
        }
        contents->setElements(selected);
        return contents;
    }

    std::unique_ptr<Control> control;
    PageRef page;
    Layer* layer = nullptr;
};

class FakeProvider: public StyleBarProvider {
public:
    FakeProvider(bool active, ContextKind kind, size_t targetKey): active(active), kind(kind), targetKey(targetKey) {}

    bool isActive() const override { return active; }
    StyleBarState state() const override {
        StyleBarState s;
        s.kind = kind;
        s.targetKey = targetKey;
        return s;
    }
    void apply(const StyleEdit&) override { ++applyCalls; }

    bool active = false;
    ContextKind kind = ContextKind::Hidden;
    size_t targetKey = 0;
    int applyCalls = 0;
};

}  // namespace

TEST(StyleBarModelTest, GroupCountAndOrder) {
    EXPECT_EQ(STYLE_GROUP_COUNT, 17U);
    EXPECT_LE(STYLE_GROUP_COUNT, 32U);
    EXPECT_EQ(static_cast<size_t>(StyleGroup::Stroke), 0U);
    EXPECT_EQ(static_cast<size_t>(StyleGroup::DrawingMode), 5U);
    EXPECT_EQ(static_cast<size_t>(StyleGroup::Order), 16U);
}

TEST(StyleBarModelTest, AlignComesBeforeOrderAlsoWhenNothingCanBeAligned) {
    StyleBarState s;
    s.kind = ContextKind::Selection;
    s.canLink = s.canOrder = true;
    s.align = xoj::align::AlignOffer{};
    EXPECT_EQ(visibleGroups(s), (std::vector<StyleGroup>{StyleGroup::Link, StyleGroup::Align, StyleGroup::Order}));
}

TEST(StyleBarControllerTest, HeldNotificationsAreSentOnceAtTheEnd) {
    StyleBarController controller;
    int told = 0;
    controller.setStateListener([&]() { ++told; });
    {
        const auto outer = controller.holdNotifications();
        controller.notifyChanged();
        {
            const auto inner = controller.holdNotifications();
            controller.notifyChanged();
        }
        EXPECT_EQ(told, 0);
    }
    EXPECT_EQ(told, 1);
    controller.notifyChanged();
    EXPECT_EQ(told, 2);
}

TEST(StyleBarModelTest, VisibleGroupsHiddenAndFittingCount) {
    StyleBarState s;
    s.kind = ContextKind::Hidden;
    s.showStroke = true;
    EXPECT_TRUE(visibleGroups(s).empty());

    const std::vector<int> widths{40, 40, 40};
    EXPECT_EQ(fittingGroupCount(widths, 4, 30, 128), 3U);
    EXPECT_EQ(fittingGroupCount(widths, 4, 30, 127), 2U);
    EXPECT_EQ(fittingGroupCount(widths, 4, 30, 74), 1U);
    EXPECT_EQ(fittingGroupCount(widths, 4, 30, 29), 0U);
}

TEST(StyleBarModelTest, TextEditorStateSuppressesAlignForLinearLabel) {
    EditorContext standalone;
    standalone.format.fontFamily = "Sans";
    standalone.format.fontSize = 14.0;
    standalone.format.bold = true;
    standalone.format.alignment = TextAlignment::CENTER;
    standalone.format.justify = true;
    auto st = makeEditorState(standalone);
    EXPECT_EQ(st.kind, ContextKind::TextEditor);
    EXPECT_EQ(st.groups, (std::vector<StyleGroup>{StyleGroup::Font, StyleGroup::TextStyle, StyleGroup::TextColor,
                                                  StyleGroup::TextAlign, StyleGroup::Link}));
    EXPECT_EQ(st.fontSize, 14.0);
    EXPECT_EQ(st.textBold, true);
    EXPECT_EQ(st.textAlignment, TextAlignment::CENTER);
    EXPECT_EQ(st.textJustify, true);

    EditorContext linearLabel = standalone;
    linearLabel.isLabel = true;
    linearLabel.isLinearLabel = true;
    auto lst = makeEditorState(linearLabel);
    EXPECT_EQ(lst.kind, ContextKind::TextEditor);
    EXPECT_EQ(lst.groups, (std::vector<StyleGroup>{StyleGroup::Font, StyleGroup::TextStyle, StyleGroup::TextColor,
                                                   StyleGroup::Link}));
    EXPECT_FALSE(lst.showTextAlign);
    EXPECT_FALSE(lst.showTextJustify);
    EXPECT_FALSE(lst.textAlignment.has_value());
    EXPECT_FALSE(lst.textJustify.has_value());
}

TEST(StyleBarModelTest, SelectionStateShapesStrokesTextAndMixed) {
    SelectionWidthTables tables;
    tables.pen = {0.42, 0.85, 1.41, 2.26, 5.67};
    tables.highlighter = {2.83, 5.67, 8.5, 14.17, 19.84};
    tables.shape = {0.85, 1.41, 2.26, 4.0, 6.0};

    // Closed labeled shape
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{10, 10}, 50, 30, 0}, Color(0xffff0000U), {});
    auto lbl = std::make_unique<Text>();
    lbl->setText("hi");
    lbl->setFont(XojFont("Sans", 16));
    lbl->setColor(Color(0xff0000ffU));
    lbl->setAlignment(TextAlignment::CENTER);
    rect->setLabel(std::move(lbl));
    auto shState = makeSelectionState({rect.get()}, tables, false, 7);
    EXPECT_EQ(shState.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width,
                                                       StyleGroup::LineStyle, StyleGroup::Corners, StyleGroup::Font,
                                                       StyleGroup::TextColor, StyleGroup::TextAlign,
                                                       StyleGroup::Opacity, StyleGroup::Link, StyleGroup::Order}));
    EXPECT_EQ(shState.fillMode, FillMode::ShapeColor);
    EXPECT_FALSE(shState.showFontFamily);
    EXPECT_FALSE(shState.showTextStyle);
    EXPECT_FALSE(shState.showTextJustify);

    // Label editor open suppresses label groups
    auto shLabelOpen = makeSelectionState({rect.get()}, tables, true, 7);
    EXPECT_FALSE(shLabelOpen.showFont);
    EXPECT_FALSE(shLabelOpen.showTextColor);
    EXPECT_FALSE(shLabelOpen.showTextAlign);

    // Pen strokes only
    auto penStroke = std::make_unique<Stroke>();
    penStroke->setToolType(StrokeTool::PEN);
    penStroke->setWidth(1.41);
    penStroke->setColor(Color(0xff112233U));
    penStroke->setFill(120);
    auto penState = makeSelectionState({penStroke.get()}, tables, false, 8);
    EXPECT_EQ(penState.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width,
                                                        StyleGroup::LineStyle, StyleGroup::Link, StyleGroup::Order}));
    EXPECT_EQ(penState.fillMode, FillMode::StrokeToggle);
    EXPECT_EQ(penState.strokeFilled, true);
    EXPECT_EQ(penState.strokeFillAlpha, uint8_t{120});
    EXPECT_EQ(penState.toolSize, TOOL_SIZE_MEDIUM);

    // Highlighter strokes only (no LineStyle)
    auto hlStroke = std::make_unique<Stroke>();
    hlStroke->setToolType(StrokeTool::HIGHLIGHTER);
    hlStroke->setWidth(8.5);
    hlStroke->setColor(Color(0x80ffff00U));
    auto hlState = makeSelectionState({hlStroke.get()}, tables, false, 9);
    EXPECT_EQ(hlState.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width,
                                                       StyleGroup::Link, StyleGroup::Order}));
    EXPECT_EQ(hlState.strokeFilled, false);
    EXPECT_EQ(hlState.toolSize, TOOL_SIZE_MEDIUM);

    // Text only
    auto text = std::make_unique<Text>();
    text->setText("hello");
    text->setFont(XojFont("Sans Bold", 15));
    text->setColor(Color(0xff224466U));
    text->setAlignment(TextAlignment::RIGHT);
    text->setJustify(true);
    auto txtState = makeSelectionState({text.get()}, tables, false, 10);
    EXPECT_EQ(txtState.groups, (std::vector<StyleGroup>{StyleGroup::Font, StyleGroup::TextStyle, StyleGroup::TextColor,
                                                        StyleGroup::TextAlign, StyleGroup::Link, StyleGroup::Order}));
    EXPECT_TRUE(txtState.showFontFamily);
    EXPECT_TRUE(txtState.showTextStyle);
    EXPECT_TRUE(txtState.showTextJustify);
    EXPECT_EQ(txtState.textBold, true);
    EXPECT_EQ(txtState.textItalic, false);
    EXPECT_EQ(txtState.textAlignment, TextAlignment::RIGHT);
    EXPECT_EQ(txtState.textJustify, true);

    // Mixed: shape + pen stroke => Stroke, Width, LineStyle, Order
    auto mixedSP = makeSelectionState({rect.get(), penStroke.get()}, tables, false, 11);
    EXPECT_EQ(mixedSP.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Width, StyleGroup::LineStyle,
                                                       StyleGroup::Link, StyleGroup::Order}));

    // Mixed: shape + highlighter => Stroke, Width, Order (no LineStyle)
    auto mixedSH = makeSelectionState({rect.get(), hlStroke.get()}, tables, false, 12);
    EXPECT_EQ(mixedSH.groups,
              (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Width, StyleGroup::Link, StyleGroup::Order}));

    // Mixed: shape + text => Stroke, Order
    auto mixedST = makeSelectionState({rect.get(), text.get()}, tables, false, 13);
    EXPECT_EQ(mixedST.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Link, StyleGroup::Order}));

    // Mixed: image + stroke => Order only
    auto img = std::make_unique<Image>();
    auto mixedIS = makeSelectionState({img.get(), penStroke.get()}, tables, false, 14);
    EXPECT_EQ(mixedIS.groups, (std::vector<StyleGroup>{StyleGroup::Link, StyleGroup::Order}));
}

TEST(StyleBarModelTest, SelectionStateLink) {
    SelectionWidthTables tables;
    Stroke a;
    Stroke b;
    const auto linkOf = [&]() { return makeSelectionState({&a, &b}, tables, false, 1).link; };

    ASSERT_TRUE(linkOf().has_value());
    EXPECT_EQ(*linkOf(), nullptr) << "nothing is linked";

    a.setLink(std::make_shared<UrlTarget>("https://example.org"));
    EXPECT_FALSE(linkOf().has_value()) << "only one of them is linked";

    b.setLink(std::make_shared<UrlTarget>("https://example.org"));
    ASSERT_TRUE(linkOf().has_value()) << "two links to the same place";
    EXPECT_TRUE(sameTarget(*linkOf(), a.getLink()));

    b.setLink(std::make_shared<UrlTarget>("https://example.com"));
    EXPECT_FALSE(linkOf().has_value());
}

TEST_F(StyleBarTest, ToolStyleProviderContextsAndHiddenTools) {
    WindowToolUi ui(*control);
    ToolStyleProvider provider({*control->getToolHandler(), *control->getSettings(), control->getStyleController(),
                                control->getToolController(), ui});
    ToolHandler* tools = control->getToolHandler();

    // Pen
    tools->selectTool(TOOL_PEN);
    ASSERT_TRUE(provider.isActive());
    auto penState = provider.state();
    EXPECT_EQ(penState.kind, ContextKind::Tool);
    EXPECT_EQ(penState.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width,
                                                        StyleGroup::LineStyle, StyleGroup::DrawingMode}));
    EXPECT_EQ(penState.fillMode, FillMode::StrokeToggle);
    EXPECT_EQ(penState.drawingType, DRAWING_TYPE_DEFAULT);

    // Drawing mode edits sync cleanly on Pen and normalize invalid/dont-change values
    for (DrawingType mode:
         {DRAWING_TYPE_COORDINATE_SYSTEM, DRAWING_TYPE_SPLINE, DRAWING_TYPE_SHAPE_RECOGNIZER, DRAWING_TYPE_DEFAULT}) {
        provider.apply(StyleEdit{.drawingType = mode});
        EXPECT_EQ(tools->getTool(TOOL_PEN).getDrawingType(), mode);
        EXPECT_EQ(provider.state().drawingType, mode);
    }
    provider.apply(StyleEdit{.drawingType = DRAWING_TYPE_DONT_CHANGE});
    EXPECT_EQ(tools->getTool(TOOL_PEN).getDrawingType(), DRAWING_TYPE_DEFAULT);
    EXPECT_EQ(provider.state().drawingType, DRAWING_TYPE_DEFAULT);

    // Direct fill alpha edit (no dialog)
    StyleEdit fillEdit;
    fillEdit.strokeFill = true;
    fillEdit.strokeFillAlpha = uint8_t{77};
    provider.apply(fillEdit);
    EXPECT_TRUE(tools->getPenFillEnabled());
    EXPECT_EQ(tools->getPenFill(), 77);

    // Highlighter
    tools->selectTool(TOOL_HIGHLIGHTER);
    ASSERT_TRUE(provider.isActive());
    auto hlState = provider.state();
    EXPECT_EQ(hlState.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width,
                                                       StyleGroup::DrawingMode}));
    provider.apply(StyleEdit{.drawingType = DRAWING_TYPE_SPLINE});
    EXPECT_EQ(tools->getTool(TOOL_HIGHLIGHTER).getDrawingType(), DRAWING_TYPE_SPLINE);
    EXPECT_EQ(provider.state().drawingType, DRAWING_TYPE_SPLINE);
    provider.apply(StyleEdit{.drawingType = DRAWING_TYPE_DEFAULT});
    EXPECT_EQ(tools->getTool(TOOL_HIGHLIGHTER).getDrawingType(), DRAWING_TYPE_DEFAULT);

    // Eraser
    tools->selectTool(TOOL_ERASER);
    ASSERT_TRUE(provider.isActive());
    auto erState = provider.state();
    EXPECT_EQ(erState.groups, (std::vector<StyleGroup>{StyleGroup::EraserMode, StyleGroup::Width}));

    // Shape (Rectangle vs Line vs Arrow)
    tools->selectTool(TOOL_SHAPE);
    tools->setShapeKind(ShapeToolKind::Rectangle);
    ASSERT_TRUE(provider.isActive());
    EXPECT_EQ(provider.state().groups,
              (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width, StyleGroup::LineStyle,
                                       StyleGroup::Corners, StyleGroup::Opacity}));
    tools->setShapeKind(ShapeToolKind::Line);
    EXPECT_EQ(provider.state().groups,
              (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Width, StyleGroup::LineStyle, StyleGroup::Path,
                                       StyleGroup::Opacity}));
    tools->setShapeKind(ShapeToolKind::Arrow);
    EXPECT_EQ(provider.state().groups,
              (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Width, StyleGroup::LineStyle, StyleGroup::Path,
                                       StyleGroup::Heads, StyleGroup::Opacity}));

    // Text + idle session defaults + sup/sub mutual exclusion without mutating Settings font
    const XojFont fontBefore = control->getSettings()->getFont();
    tools->selectTool(TOOL_TEXT);
    ASSERT_TRUE(provider.isActive());
    auto txtState = provider.state();
    EXPECT_EQ(txtState.groups, (std::vector<StyleGroup>{StyleGroup::Font, StyleGroup::TextStyle, StyleGroup::TextColor,
                                                        StyleGroup::TextAlign}));
    EXPECT_EQ(txtState.textBold, false);
    EXPECT_EQ(txtState.textItalic, false);

    StyleEdit textEdit;
    textEdit.bold = true;
    textEdit.italic = true;
    textEdit.underline = true;
    textEdit.superscript = true;
    provider.apply(textEdit);
    EXPECT_TRUE(tools->getTextDefaultBold());
    EXPECT_TRUE(tools->getTextDefaultItalic());
    EXPECT_NE(tools->getTextDefaultAttributes() & Text::UNDERLINE, 0U);
    EXPECT_NE(tools->getTextDefaultAttributes() & Text::SUPERSCRIPT, 0U);
    EXPECT_EQ(tools->getTextDefaultAttributes() & Text::SUBSCRIPT, 0U);
    EXPECT_EQ(control->getSettings()->getFont(), fontBefore);

    StyleEdit subEdit;
    subEdit.subscript = true;
    provider.apply(subEdit);
    EXPECT_EQ(tools->getTextDefaultAttributes() & Text::SUPERSCRIPT, 0U);
    EXPECT_NE(tools->getTextDefaultAttributes() & Text::SUBSCRIPT, 0U);

    // Hidden tools
    for (ToolType hidden: {TOOL_LASER_POINTER_PEN, TOOL_LASER_POINTER_HIGHLIGHTER, TOOL_SMART_SELECT, TOOL_SELECT_RECT,
                           TOOL_SELECT_REGION, TOOL_SELECT_OBJECT, TOOL_HAND, TOOL_IMAGE, TOOL_LINK,
                           TOOL_VERTICAL_SPACE, TOOL_PLAY_OBJECT}) {
        tools->selectTool(hidden);
        EXPECT_FALSE(provider.isActive()) << "ToolType " << static_cast<int>(hidden) << " should be hidden";
        EXPECT_EQ(provider.state().kind, ContextKind::Hidden);
    }
}

TEST(StyleBarControllerTest, ProviderPriorityAndReentrancyGuard) {
    auto p1 = std::make_unique<FakeProvider>(false, ContextKind::TextEditor, 1);
    auto p2 = std::make_unique<FakeProvider>(true, ContextKind::Selection, 2);
    auto p3 = std::make_unique<FakeProvider>(true, ContextKind::Tool, 3);
    auto* r1 = p1.get();
    auto* r2 = p2.get();
    auto* r3 = p3.get();

    std::vector<std::unique_ptr<StyleBarProvider>> list;
    list.push_back(std::move(p1));
    list.push_back(std::move(p2));
    list.push_back(std::move(p3));
    StyleBarController controller(std::move(list));

    EXPECT_EQ(controller.state().kind, ContextKind::Selection);
    controller.apply(StyleEdit{});
    EXPECT_EQ(r1->applyCalls, 0);
    EXPECT_EQ(r2->applyCalls, 1);
    EXPECT_EQ(r3->applyCalls, 0);

    r1->active = true;
    EXPECT_EQ(controller.state().kind, ContextKind::TextEditor);
    controller.apply(StyleEdit{});
    EXPECT_EQ(r1->applyCalls, 1);

    // Re-entrant notify delivers at most once more
    int calls = 0;
    controller.setStateListener([&]() {
        ++calls;
        if (calls < 5) {
            controller.notifyChanged();
        }
    });
    controller.notifyChanged();
    EXPECT_EQ(calls, 2);
}

TEST_F(StyleBarTest, SelectionTextFormattingSingleUndoAndMutualExclusion) {
    auto a = makeText("alpha", XojFont("Sans", 12), Color(0xff000000U), TextAlignment::LEFT, false);
    auto b = makeText("beta", XojFont("Serif", 18), Color(0xff112233U), TextAlignment::RIGHT, true);
    Text* pa = a.get();
    Text* pb = b.get();

    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(a));
    elements.push_back(std::move(b));
    auto contents = select(std::move(elements));

    // Alignment: one undo restores both boxes
    auto alignUndo = contents->applyStyleEdit({.textAlignment = TextAlignment::CENTER}, {});
    ASSERT_TRUE(alignUndo);
    EXPECT_EQ(pa->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(pb->getAlign(), TextAlignment::CENTER);
    EXPECT_TRUE(alignUndo->undo(control.get()));
    EXPECT_EQ(pa->getAlign(), TextAlignment::LEFT);
    EXPECT_EQ(pb->getAlign(), TextAlignment::RIGHT);
    EXPECT_TRUE(alignUndo->redo(control.get()));
    EXPECT_EQ(pa->getAlign(), TextAlignment::CENTER);
    EXPECT_EQ(pb->getAlign(), TextAlignment::CENTER);

    // No-op produces no undo
    EXPECT_EQ(contents->applyStyleEdit({.textAlignment = TextAlignment::CENTER}, {}), nullptr);

    // Bold preserves family & size of each box
    auto boldUndo = contents->applyStyleEdit({.bold = true}, {});
    ASSERT_TRUE(boldUndo);
    EXPECT_TRUE(Text::isBold(pa->getFont()));
    EXPECT_TRUE(Text::isBold(pb->getFont()));
    EXPECT_EQ(Text::familyOf(pa->getFont()), "Sans");
    EXPECT_EQ(Text::familyOf(pb->getFont()), "Serif");
    EXPECT_DOUBLE_EQ(pa->getFontSize(), 12.0);
    EXPECT_DOUBLE_EQ(pb->getFontSize(), 18.0);
    EXPECT_TRUE(boldUndo->undo(control.get()));
    EXPECT_FALSE(Text::isBold(pa->getFont()));
    EXPECT_FALSE(Text::isBold(pb->getFont()));

    // Superscript then subscript enforces mutual exclusion
    auto supUndo = contents->applyStyleEdit({.superscript = true}, {});
    ASSERT_TRUE(supUndo);
    EXPECT_NE(pa->getAttributesAtByteOffset(0) & Text::SUPERSCRIPT, 0U);
    EXPECT_NE(pb->getAttributesAtByteOffset(0) & Text::SUPERSCRIPT, 0U);
    auto subUndo = contents->applyStyleEdit({.subscript = true}, {});
    ASSERT_TRUE(subUndo);
    EXPECT_EQ(pa->getAttributesAtByteOffset(0) & Text::SUPERSCRIPT, 0U);
    EXPECT_NE(pa->getAttributesAtByteOffset(0) & Text::SUBSCRIPT, 0U);
    EXPECT_EQ(pb->getAttributesAtByteOffset(0) & Text::SUPERSCRIPT, 0U);
    EXPECT_NE(pb->getAttributesAtByteOffset(0) & Text::SUBSCRIPT, 0U);
    EXPECT_TRUE(subUndo->undo(control.get()));
    EXPECT_NE(pa->getAttributesAtByteOffset(0) & Text::SUPERSCRIPT, 0U);
    EXPECT_EQ(pa->getAttributesAtByteOffset(0) & Text::SUBSCRIPT, 0U);

    // Font family edit preserves size
    auto famUndo = contents->applyStyleEdit({.fontFamily = "Monospace"}, {});
    ASSERT_TRUE(famUndo);
    EXPECT_EQ(Text::familyOf(pa->getFont()), "Monospace");
    EXPECT_EQ(Text::familyOf(pb->getFont()), "Monospace");
    EXPECT_DOUBLE_EQ(pa->getFontSize(), 12.0);
    EXPECT_DOUBLE_EQ(pb->getFontSize(), 18.0);
    EXPECT_TRUE(famUndo->undo(control.get()));
    EXPECT_EQ(Text::familyOf(pa->getFont()), "Sans");
    EXPECT_EQ(Text::familyOf(pb->getFont()), "Serif");

    // Font size edit preserves family
    auto sizeUndo = contents->applyStyleEdit({.fontSize = 22.0}, {});
    ASSERT_TRUE(sizeUndo);
    EXPECT_DOUBLE_EQ(pa->getFontSize(), 22.0);
    EXPECT_DOUBLE_EQ(pb->getFontSize(), 22.0);
    EXPECT_EQ(Text::familyOf(pa->getFont()), "Sans");
    EXPECT_EQ(Text::familyOf(pb->getFont()), "Serif");
    EXPECT_TRUE(sizeUndo->undo(control.get()));
    EXPECT_DOUBLE_EQ(pa->getFontSize(), 12.0);
    EXPECT_DOUBLE_EQ(pb->getFontSize(), 18.0);
}

TEST_F(StyleBarTest, HighlightOfSelectedTexts) {
    const Color yellow(0x80ffe066U);
    auto a = makeText("alpha");
    auto b = makeText("beta", XojFont("Serif", 18));
    b->setBold(1, 3, true);
    b->setHighlightRange(0, 2, yellow);
    Text* pa = a.get();
    Text* pb = b.get();

    // No highlight, mixed inside one text, mixed between two, and all the same
    const auto none = makeSelectionState({pa}, {}, false, 1).textHighlight;
    ASSERT_TRUE(none);
    EXPECT_FALSE(*none);
    EXPECT_FALSE(makeSelectionState({pb}, {}, false, 1).textHighlight);
    EXPECT_FALSE(makeSelectionState({pa, pb}, {}, false, 1).textHighlight);
    EXPECT_TRUE(makeSelectionState({pa, pb}, {}, false, 1).showTextHighlight);

    std::vector<std::unique_ptr<Element>> elements;
    elements.push_back(std::move(a));
    elements.push_back(std::move(b));
    auto contents = select(std::move(elements));
    StyleEdit edit;
    edit.textHighlight = std::optional(yellow);
    auto undo = contents->applyStyleEdit(edit, {});
    ASSERT_TRUE(undo);
    const auto all = makeSelectionState({pa, pb}, {}, false, 1).textHighlight;
    ASSERT_TRUE(all);
    EXPECT_EQ(*all, yellow);
    EXPECT_TRUE(Text::isBold(pb->getFontAtByteOffset(1)));
    EXPECT_FALSE(contents->applyStyleEdit(edit, {})) << "nothing to change";

    ASSERT_TRUE(undo->undo(control.get()));
    EXPECT_FALSE(pa->getHighlightAtByteOffset(0));
    EXPECT_EQ(pb->getHighlightAtByteOffset(1), yellow);
    EXPECT_FALSE(pb->getHighlightAtByteOffset(2));
    ASSERT_TRUE(undo->redo(control.get()));
    EXPECT_EQ(pb->getHighlightAtByteOffset(3), yellow);

    edit.textHighlight = std::optional<Color>();
    ASSERT_TRUE(contents->applyStyleEdit(edit, {}));
    EXPECT_FALSE(pa->getHighlightAtByteOffset(0));
    EXPECT_TRUE(Text::isBold(pb->getFontAtByteOffset(1)));
}

TEST_F(StyleBarTest, HighlightColorUsedLastIsRemembered) {
    ToolHandler* tools = control->getToolHandler();
    EXPECT_EQ(tools->getTextHighlightColor(), Color(255, 224, 102, 0x80));
    tools->setTextHighlightColor(Color(0x40123456U));
    tools->saveState();
    ToolHandler other(control->getSettings());  // Loading tells nobody
    other.loadState();
    EXPECT_EQ(other.getTextHighlightColor(), Color(0x40123456U));
}

TEST_F(StyleBarTest, ToolStyleProviderLatexShowsColorAndUpdatesToolColor) {
    auto* tools = control->getToolHandler();
    tools->selectTool(TOOL_LATEX);
    tools->getTool(TOOL_LATEX).setColor(Color(0xff112233U));

    WindowToolUi ui(*control);
    ToolStyleProvider provider({*control->getToolHandler(), *control->getSettings(), control->getStyleController(),
                                control->getToolController(), ui});
    EXPECT_TRUE(provider.isActive());

    const StyleBarState st = provider.state();
    EXPECT_EQ(st.kind, ContextKind::Tool);
    EXPECT_TRUE(st.showStroke);
    EXPECT_TRUE(st.colorOnlyLabel);
    ASSERT_TRUE(st.color.has_value());
    EXPECT_EQ(*st.color, Color(0xff112233U));
    EXPECT_EQ(st.groups, (std::vector<StyleGroup>{StyleGroup::Stroke}));

    provider.apply(StyleEdit{.color = Color(0x80aa5500U)});
    EXPECT_EQ(tools->getTool(TOOL_LATEX).getColor(), Color(0xffaa5500U));
}

TEST(StyleBarModelTest, SelectionStateTexImagesSoloAndMixed) {
    SelectionWidthTables tables;

    auto texA = std::make_unique<TexImage>();
    texA->setColor(Color(0xffff0000U));
    auto texB = std::make_unique<TexImage>();
    texB->setColor(Color(0xffff0000U));

    // Single / uniform TexImage selection
    auto solo = makeSelectionState({texA.get(), texB.get()}, tables, false, 41);
    EXPECT_TRUE(solo.showStroke);
    EXPECT_TRUE(solo.colorOnlyLabel);
    EXPECT_TRUE(solo.canOrder);
    ASSERT_TRUE(solo.color.has_value());
    EXPECT_EQ(*solo.color, Color(0xffff0000U));
    EXPECT_EQ(solo.groups, (std::vector<StyleGroup>{StyleGroup::Stroke, StyleGroup::Link, StyleGroup::Order}));

    // Differing TexImage colors -> mixed
    texB->setColor(Color(0xff00ff00U));
    auto mixedTex = makeSelectionState({texA.get(), texB.get()}, tables, false, 42);
    EXPECT_TRUE(mixedTex.showStroke);
    EXPECT_TRUE(mixedTex.colorOnlyLabel);
    EXPECT_FALSE(mixedTex.color.has_value());

    // Mixed TexImage + Shape + Stroke (uniform color)
    auto rect = Shape::makeClosed(ShapeKind::Rectangle, {{10, 10}, 40, 20, 0}, Color(0xffff0000U), {});
    auto stroke = std::make_unique<Stroke>();
    stroke->setToolType(StrokeTool::PEN);
    stroke->setColor(Color(0xffff0000U));
    auto mixedAll = makeSelectionState({texA.get(), rect.get(), stroke.get()}, tables, false, 43);
    EXPECT_TRUE(mixedAll.showStroke);
    EXPECT_FALSE(mixedAll.colorOnlyLabel);
    EXPECT_TRUE(mixedAll.canOrder);
    ASSERT_TRUE(mixedAll.color.has_value());
    EXPECT_EQ(*mixedAll.color, Color(0xffff0000U));

    // Mixed TexImage + Text (different color) -> showStroke, color empty
    auto text = std::make_unique<Text>();
    text->setColor(Color(0xff0000ffU));
    auto mixedText = makeSelectionState({texA.get(), text.get()}, tables, false, 44);
    EXPECT_TRUE(mixedText.showStroke);
    EXPECT_FALSE(mixedText.color.has_value());
}
