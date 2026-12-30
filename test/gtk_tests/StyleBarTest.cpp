/*
 * Xournal++
 *
 * GTK tests of the contextual style bar (StyleBar) against a fake StyleBarSource
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>  // for find
#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr, make_unique
#include <string>      // for string
#include <utility>     // for move, pair
#include <vector>      // for vector

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ToolEnums.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/stylebar/StyleBarSource.h"
#include "gui/FontWindows.h"
#include "gui/stylebar/StyleBar.h"
#include "gui/stylebar/StyleRowBox.h"
#include "gui/toolbarMenubar/SizeDot.h"
#include "gui/toolbarMenubar/SizeOrFontItem.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "model/LineStyle.h"
#include "model/LinkTarget.h"
#include "model/ShapeTypes.h"
#include "model/TextAlignment.h"
#include "util/Color.h"
#include "util/GtkUtil.h"
#include "util/raii/GObjectSPtr.h"

#include "StyleBarTestPeer.h"
#include "WaitFor.h"
#include "filesystem.h"

using namespace xoj::stylebar;

namespace {
using xoj::test::waitFor;

class FakeSource: public StyleBarSource {
public:
    StyleBarState st;
    int applyCount = 0;
    StyleEdit lastEdit;
    std::function<void()> listener;

    StyleBarState state() const override { return st; }
    void apply(const StyleEdit& edit) override {
        ++applyCount;
        lastEdit = edit;
        if (onApply) {
            onApply();
        }
    }
    std::function<void()> onApply;
    void setStateListener(std::function<void()> cb) override { listener = std::move(cb); }
};

StyleBarState rectangles(size_t key = 1) {
    StyleBarState st;
    st.kind = ContextKind::Selection;
    st.targetKey = key;
    st.widthTable = {0.42, 0.85, 1.41, 2.26, 5.67};
    st.count = 2;
    st.allClosed = true;
    st.allCornered = true;
    st.showStroke = true;
    st.fillMode = FillMode::ShapeColor;
    st.showWidth = true;
    st.showLineStyle = true;
    st.showOpacity = true;
    st.canLink = true;
    st.canOrder = true;
    st.color = Color(0xff0000ffU);
    st.fill = std::optional<Color>{};
    st.width = 1.41;
    st.toolSize = TOOL_SIZE_MEDIUM;
    st.lineStyle = LineStyle{};
    st.corners = ShapeCorners::Round;
    st.opacity = 1.0;
    finalizeGroups(st);
    return st;
}

StyleBarState arrows(size_t key = 2) {
    StyleBarState st = rectangles(key);
    st.allClosed = false;
    st.allCornered = false;
    st.allLinear = true;
    st.fillMode = FillMode::None;
    st.showHeads = true;
    st.fill.reset();
    st.corners.reset();
    st.pathMode = PathMode::Curved;
    st.startHead = ArrowHead::None;
    st.endHead = ArrowHead::Arrow;
    finalizeGroups(st);
    return st;
}

StyleBarState labelled(StyleBarState st = rectangles()) {
    st.hasLabel = true;
    st.showFont = true;
    st.showFontFamily = false;
    st.showTextStyle = false;
    st.showTextColor = true;
    st.showTextAlign = st.allClosed;
    st.showTextJustify = false;
    st.fontSize = 18;
    st.textAlignment = TextAlignment::CENTER;
    st.textColor = Color(0xff00ff00U);
    finalizeGroups(st);
    return st;
}

StyleBarState penTool(size_t key = 10) {
    StyleBarState st;
    st.kind = ContextKind::Tool;
    st.targetKey = key;
    st.count = 1;
    st.showStroke = true;
    st.fillMode = FillMode::StrokeToggle;
    st.showWidth = true;
    st.showLineStyle = true;
    st.showDrawingMode = true;
    st.color = Color(0xff0000ffU);
    st.strokeFilled = false;
    st.strokeFillAlpha = 128;
    st.widthTable = {0.42, 0.85, 1.41, 2.26, 5.67};
    st.toolSize = TOOL_SIZE_MEDIUM;
    st.width = 1.41;
    st.lineStyle = LineStyle{};
    st.drawingType = DRAWING_TYPE_DEFAULT;
    finalizeGroups(st);
    return st;
}

StyleBarState highlighterTool(size_t key = 11) {
    StyleBarState st = penTool(key);
    st.showLineStyle = false;
    st.lineStyle.reset();
    finalizeGroups(st);
    return st;
}

StyleBarState eraserTool(size_t key = 12) {
    StyleBarState st;
    st.kind = ContextKind::Tool;
    st.targetKey = key;
    st.count = 1;
    st.showEraserMode = true;
    st.showWidth = true;
    st.eraserType = ERASER_TYPE_DEFAULT;
    st.widthTable = {3.0, 5.0, 10.0, 20.0, 40.0};
    st.toolSize = TOOL_SIZE_MEDIUM;
    st.width = 10.0;
    finalizeGroups(st);
    return st;
}

StyleBarState textEditorState(size_t key = 20, bool linearLabel = false) {
    StyleBarState st;
    st.kind = ContextKind::TextEditor;
    st.targetKey = key;
    st.count = 1;
    st.showFont = true;
    st.showFontFamily = true;
    st.showTextStyle = true;
    st.showTextColor = true;
    st.showTextAlign = !linearLabel;
    st.showTextJustify = !linearLabel;
    st.fontFamily = "Sans";
    st.fontSize = 14;
    st.textBold = true;
    st.textItalic = false;
    st.textUnderline = false;
    st.textStrikethrough = false;
    st.textSuperscript = false;
    st.textSubscript = false;
    st.textColor = Color(0xff112233U);
    st.showTextHighlight = true;
    st.textHighlight = std::optional<Color>{};
    st.lastTextHighlight = Color(0x80ffe066U);
    if (!linearLabel) {
        st.textAlignment = TextAlignment::LEFT;
        st.textJustify = true;
    }
    finalizeGroups(st);
    return st;
}

GtkWidget* findByName(GtkWidget* root, const std::string& name) {
    if (!root) {
        return nullptr;
    }
    if (name == gtk_widget_get_name(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findByName(c, name)) {
            return found;
        }
    }
    return nullptr;
}

GtkWidget* findFirst(GtkWidget* root, GType type) {
    if (!root) {
        return nullptr;
    }
    if (G_TYPE_CHECK_INSTANCE_TYPE(root, type)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findFirst(c, type)) {
            return found;
        }
    }
    return nullptr;
}

void collectToggles(GtkWidget* root, std::vector<GtkToggleButton*>& out) {
    if (GTK_IS_TOGGLE_BUTTON(root)) {
        out.push_back(GTK_TOGGLE_BUTTON(root));
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        collectToggles(c, out);
    }
}

void collectButtons(GtkWidget* root, std::vector<GtkWidget*>& out) {
    if (GTK_IS_BUTTON(root) || GTK_IS_TOGGLE_BUTTON(root) || GTK_IS_MENU_BUTTON(root)) {
        out.push_back(root);
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        collectButtons(c, out);
    }
}

void collectWithClass(GtkWidget* root, const char* cssClass, std::vector<GtkWidget*>& out) {
    if (gtk_widget_has_css_class(root, cssClass)) {
        out.push_back(root);
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        collectWithClass(c, cssClass, out);
    }
}

std::string labelText(GtkWidget* w) {
    auto* label = GTK_LABEL(findFirst(w, GTK_TYPE_LABEL));
    return label ? gtk_label_get_text(label) : "";
}

bool inRow(GtkWidget* w) { return w && gtk_widget_get_visible(w) && gtk_widget_get_child_visible(w); }

/// How the row looks at this width when it is at rest. While its width is animated, it takes what will fit in the end,
/// and a slow computer may not have drawn one frame of that yet.
void allocateRow(GtkWidget* row, int width) {
    xoj_style_row_box_stop_width_animation(XOJ_STYLE_ROW_BOX(row));
    int height = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_VERTICAL, -1, nullptr, &height, nullptr, nullptr);
    gtk_widget_allocate(row, width, height, -1, nullptr);
}

class StyleBarTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        xoj::util::gtk::keepClosedChoosersUntilReported();
        palette = std::make_unique<Palette>(fs::path{});
        palette->load_default();

        window = gtk_window_new();
        g_object_ref_sink(window);
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        revealer = GTK_REVEALER(gtk_revealer_new());
        gtk_revealer_set_transition_type(revealer, GTK_REVEALER_TRANSITION_TYPE_NONE);
        slot = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
        clamp = ADW_CLAMP(adw_clamp_new());
        adw_clamp_set_maximum_size(clamp, 10000);
        adw_clamp_set_tightening_threshold(clamp, 10000);
        adw_clamp_set_child(clamp, GTK_WIDGET(slot));
        gtk_revealer_set_child(revealer, GTK_WIDGET(clamp));
        gtk_box_append(GTK_BOX(box), GTK_WIDGET(revealer));
        gtk_box_append(GTK_BOX(box), gtk_label_new("canvas"));
        gtk_window_set_child(GTK_WINDOW(window), box);
        gtk_window_set_default_size(GTK_WINDOW(window), 1400, 240);

        bar = std::make_unique<StyleBar>(revealer, slot, &source, [this]() -> const Palette& { return *palette; });
        gtk_window_present(GTK_WINDOW(window));
        pump(100);
    }

    void TearDown() override {
        bar.reset();
        if (window) {
            gtk_window_destroy(GTK_WINDOW(window));
            g_object_unref(window);
            window = nullptr;
        }
        pump(0);
    }

    static void pump(int ms) {
        const gint64 end = g_get_monotonic_time() + ms * 1000;
        do {
            while (g_main_context_iteration(nullptr, false)) {}
            if (ms) {
                g_usleep(5000);
            }
        } while (g_get_monotonic_time() < end);
    }

    void setState(const StyleBarState& st) {
        source.st = st;
        bar->refresh();
        pump(30);
    }

    bool groupVisible(const char* group) {
        GtkWidget* w = findByName(GTK_WIDGET(slot), std::string("styleBarGroup-") + group);
        EXPECT_NE(w, nullptr) << group;
        return w && gtk_widget_get_visible(w);
    }

    FakeSource source;
    std::unique_ptr<Palette> palette;
    GtkWidget* window = nullptr;
    GtkRevealer* revealer = nullptr;
    GtkBox* slot = nullptr;
    AdwClamp* clamp = nullptr;
    std::unique_ptr<StyleBar> bar;
};

}  // namespace

TEST_F(StyleBarTest, HiddenWithoutContext) {
    setState(rectangles());
    EXPECT_TRUE(gtk_revealer_get_reveal_child(revealer));
    setState(StyleBarState{});
    EXPECT_FALSE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_NE(findByName(GTK_WIDGET(slot), "styleBarRow"), nullptr);
}

TEST_F(StyleBarTest, PenHighlighterEraserContexts) {
    // Pen
    setState(penTool());
    EXPECT_TRUE(groupVisible("stroke"));
    EXPECT_TRUE(groupVisible("fill"));
    EXPECT_TRUE(groupVisible("width"));
    EXPECT_TRUE(groupVisible("lineStyle"));
    EXPECT_TRUE(groupVisible("drawingMode"));
    EXPECT_FALSE(groupVisible("eraserMode"));
    EXPECT_FALSE(groupVisible("opacity"));
    EXPECT_FALSE(groupVisible("order"));

    // LineStyle has 4 toggles (Solid, Dashed, Dash-dot, Dotted)
    std::vector<GtkToggleButton*> lsToggles;
    collectToggles(bar->groupWidget(StyleGroup::LineStyle), lsToggles);
    ASSERT_EQ(lsToggles.size(), 4u);

    // DrawingMode has 4 mutually exclusive toggles
    GtkWidget* dmGroup = bar->groupWidget(StyleGroup::DrawingMode);
    EXPECT_NE(findByName(dmGroup, "styleBarDrawDefault"), nullptr);
    EXPECT_NE(findByName(dmGroup, "styleBarDrawCoord"), nullptr);
    EXPECT_NE(findByName(dmGroup, "styleBarDrawSpline"), nullptr);
    EXPECT_NE(findByName(dmGroup, "styleBarDrawRecognizer"), nullptr);
    EXPECT_NE(findByName(bar->menuGroupWidget(StyleGroup::DrawingMode), "styleBarMenuGroup-drawingMode"), nullptr);
    std::vector<GtkToggleButton*> dmToggles;
    collectToggles(dmGroup, dmToggles);
    ASSERT_EQ(dmToggles.size(), 4u);
    EXPECT_TRUE(gtk_toggle_button_get_active(dmToggles[0]));
    EXPECT_FALSE(gtk_toggle_button_get_active(dmToggles[1]));
    EXPECT_FALSE(gtk_toggle_button_get_active(dmToggles[2]));
    EXPECT_FALSE(gtk_toggle_button_get_active(dmToggles[3]));

    // Click Spline toggle: emits edit and keeps mutual exclusion
    gtk_toggle_button_set_active(dmToggles[2], true);
    pump(30);
    EXPECT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.drawingType.has_value());
    EXPECT_EQ(*source.lastEdit.drawingType, DRAWING_TYPE_SPLINE);
    EXPECT_FALSE(gtk_toggle_button_get_active(dmToggles[0]));
    EXPECT_TRUE(gtk_toggle_button_get_active(dmToggles[2]));
    source.applyCount = 0;

    // Highlighter: no LineStyle, keeps DrawingMode
    setState(highlighterTool());
    EXPECT_TRUE(groupVisible("stroke"));
    EXPECT_TRUE(groupVisible("fill"));
    EXPECT_TRUE(groupVisible("width"));
    EXPECT_FALSE(groupVisible("lineStyle"));
    EXPECT_TRUE(groupVisible("drawingMode"));

    // Eraser: EraserMode + Width, no DrawingMode
    setState(eraserTool());
    EXPECT_TRUE(groupVisible("eraserMode"));
    EXPECT_TRUE(groupVisible("width"));
    EXPECT_FALSE(groupVisible("stroke"));
    EXPECT_FALSE(groupVisible("fill"));
    EXPECT_FALSE(groupVisible("drawingMode"));

    std::vector<GtkToggleButton*> erToggles;
    collectToggles(bar->groupWidget(StyleGroup::EraserMode), erToggles);
    ASSERT_EQ(erToggles.size(), 3u);
    EXPECT_TRUE(gtk_toggle_button_get_active(erToggles[0]));
    gtk_toggle_button_set_active(erToggles[2], true);
    pump(30);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.eraserType.has_value());
    EXPECT_EQ(*source.lastEdit.eraserType, ERASER_TYPE_DELETE_STROKE);
}

TEST_F(StyleBarTest, AdaptiveFillSwitchesBetweenShapeColorAndStrokeToggleWithoutLeakingHandlers) {
    setState(rectangles());
    const size_t initialHandlers = bar->handlerCount();

    auto* fillBtn = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Fill), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(fillBtn, nullptr);
    gtk_menu_button_popup(fillBtn);
    pump(60);
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(fillBtn));
    auto* stack = GTK_STACK(findFirst(popover, GTK_TYPE_STACK));
    ASSERT_NE(stack, nullptr);
    EXPECT_STREQ(gtk_stack_get_visible_child_name(stack), "shape");
    GtkWidget* noFillBtn = findByName(popover, "styleBarNoFill");
    ASSERT_NE(noFillBtn, nullptr);
    EXPECT_TRUE(gtk_widget_has_css_class(noFillBtn, "selected"));
    EXPECT_NE(findByName(popover, "styleBarFillCustom"), nullptr);
    auto filledRect = rectangles(2);
    filledRect.fill = Color(0xff0000ffU);
    setState(filledRect);
    EXPECT_FALSE(gtk_widget_has_css_class(noFillBtn, "selected"));
    gtk_popover_popdown(GTK_POPOVER(popover));
    pump(30);

    // Switch to Pen (StrokeToggle mode)
    setState(penTool());
    gtk_menu_button_popup(fillBtn);
    pump(60);
    EXPECT_STREQ(gtk_stack_get_visible_child_name(stack), "stroke");
    GtkWidget* filledSwitch = findByName(popover, "styleBarStrokeFilled");
    ASSERT_NE(filledSwitch, nullptr);
    ASSERT_TRUE(GTK_IS_SWITCH(filledSwitch));
    EXPECT_NE(findByName(popover, "styleBarStrokeFillOpacity"), nullptr);
    gtk_switch_set_active(GTK_SWITCH(filledSwitch), true);
    pump(30);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.strokeFill.has_value());
    EXPECT_TRUE(*source.lastEdit.strokeFill);

    // Switch back and forth several times: handler count stays constant
    for (int i = 0; i < 4; ++i) {
        setState(rectangles(static_cast<size_t>(100 + i)));
        setState(penTool(static_cast<size_t>(200 + i)));
    }
    EXPECT_EQ(bar->handlerCount(), initialHandlers);
}

TEST_F(StyleBarTest, WidthIsFiveStrokeCircles) {
    auto st = rectangles();
    st.toolSize = TOOL_SIZE_THICK;
    st.width = st.widthTable->at(TOOL_SIZE_THICK);
    setState(st);
    std::vector<GtkToggleButton*> toggles;
    collectToggles(bar->groupWidget(StyleGroup::Width), toggles);
    ASSERT_EQ(toggles.size(), 5u);
    for (size_t i = 0; i < toggles.size(); ++i) {
        GtkWidget* dot = gtk_button_get_child(GTK_BUTTON(toggles[i]));
        ASSERT_NE(dot, nullptr) << i;
        EXPECT_EQ(xoj::toolbar::getSizeDot(dot), static_cast<ToolSize>(i)) << i;
        EXPECT_EQ(gtk_toggle_button_get_active(toggles[i]), i == TOOL_SIZE_THICK) << i;
        EXPECT_NE(gtk_widget_get_tooltip_text(GTK_WIDGET(toggles[i])), nullptr) << i;
    }
    st.toolSize.reset();
    st.width = 3.0;
    setState(st);
    for (auto* t: toggles) {
        EXPECT_FALSE(gtk_toggle_button_get_active(t));
    }
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, TextEditorControlsAndFocusRestoreOnPopoverClose) {
    const auto focusRestored = std::make_shared<int>(0);  // the bar outlives the test body
    bar->setFocusCanvasCallback([focusRestored]() { ++*focusRestored; });

    setState(textEditorState());
    EXPECT_TRUE(groupVisible("font"));
    EXPECT_TRUE(groupVisible("textStyle"));
    EXPECT_TRUE(groupVisible("textColor"));
    EXPECT_TRUE(groupVisible("textAlign"));
    EXPECT_FALSE(groupVisible("stroke"));
    EXPECT_FALSE(groupVisible("width"));

    // Font family button visible and size stepper works
    GtkWidget* familyBtn = findByName(bar->groupWidget(StyleGroup::Font), "styleBarFontFamily");
    ASSERT_NE(familyBtn, nullptr);
    EXPECT_TRUE(gtk_widget_get_visible(familyBtn));
    EXPECT_EQ(labelText(familyBtn), "Sans");

    GtkWidget* decBtn = findByName(bar->groupWidget(StyleGroup::Font), "styleBarFontSizeDec");
    GtkWidget* incBtn = findByName(bar->groupWidget(StyleGroup::Font), "styleBarFontSizeInc");
    ASSERT_NE(decBtn, nullptr);
    ASSERT_NE(incBtn, nullptr);
    g_signal_emit_by_name(incBtn, "clicked");
    pump(20);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.fontSizeDelta.has_value());
    EXPECT_DOUBLE_EQ(*source.lastEdit.fontSizeDelta, 1.0);

    // All 6 text style toggles exist with tooltips
    GtkWidget* styleGroup = bar->groupWidget(StyleGroup::TextStyle);
    for (const char* name: {"styleBarBold", "styleBarItalic", "styleBarUnderline", "styleBarStrikethrough",
                            "styleBarSuperscript", "styleBarSubscript"}) {
        GtkWidget* btn = findByName(styleGroup, name);
        ASSERT_NE(btn, nullptr) << name;
        EXPECT_NE(gtk_widget_get_tooltip_text(btn), nullptr) << name;
    }
    for (const auto& [name, tooltip]:
         {std::pair{"styleBarBold", "Bold (Ctrl+B)"}, std::pair{"styleBarItalic", "Italic (Ctrl+I)"},
          std::pair{"styleBarUnderline", "Underline (Ctrl+U)"},
          std::pair{"styleBarStrikethrough", "Strikethrough (Ctrl+Shift+X)"}}) {
        EXPECT_STREQ(gtk_widget_get_tooltip_text(findByName(styleGroup, name)), tooltip) << name;
    }

    // Justify toggle visible in TextEditor
    GtkWidget* justify = findByName(bar->groupWidget(StyleGroup::TextAlign), "styleBarTextJustify");
    ASSERT_NE(justify, nullptr);
    EXPECT_TRUE(gtk_widget_get_visible(justify));

    // Closing a popover in TextEditor restores canvas focus
    auto* colorBtn = GTK_MENU_BUTTON(findByName(bar->groupWidget(StyleGroup::TextColor), "styleBarTextColor"));
    ASSERT_NE(colorBtn, nullptr);
    gtk_menu_button_popup(colorBtn);
    pump(60);
    gtk_popover_popdown(gtk_menu_button_get_popover(colorBtn));
    pump(60);
    EXPECT_GE(*focusRestored, 1);

    // Linear label hides align/justify
    setState(textEditorState(21, true));
    EXPECT_FALSE(groupVisible("textAlign"));
}

TEST_F(StyleBarTest, buttonsWhichShowAValueGiveItToAScreenReader) {
    const auto expectName = [](GtkWidget* button, const std::string& name) {
        ASSERT_NE(button, nullptr) << name;
        g_autofree char* problem = gtk_test_accessible_check_property(
                GTK_ACCESSIBLE(button), GTK_ACCESSIBLE_PROPERTY_LABEL, name.c_str(), nullptr);
        EXPECT_STREQ(problem, nullptr) << name;
    };
    const auto menuButton = [this](StyleGroup group) {
        return findFirst(bar->groupWidget(group), GTK_TYPE_MENU_BUTTON);
    };

    StyleBarState text = textEditorState();
    text.fontFamily = "Serif";
    text.textHighlight = std::optional<Color>(Color(0x80123456U));
    setState(text);
    GtkWidget* font = bar->groupWidget(StyleGroup::Font);
    expectName(findByName(font, "styleBarFontFamily"), "Font family, Serif");
    expectName(findByName(font, "styleBarFontSize"), "Font size, 14 pt");
    GtkWidget* colors = bar->groupWidget(StyleGroup::TextColor);
    expectName(findByName(colors, "styleBarTextColor"), "Text colour, #112233");
    expectName(findByName(colors, "styleBarHighlightColors"), "Highlight colors, #123456");
    text.fontFamily.reset();
    text.fontSize.reset();
    setState(text);
    expectName(findByName(font, "styleBarFontFamily"), "Font family, Mixed");
    expectName(findByName(font, "styleBarFontSize"), "Font size, Mixed");

    StyleBarState shapes = rectangles();
    shapes.color = Color(0xff010203U);
    shapes.opacity = 0.5;
    setState(shapes);
    expectName(menuButton(StyleGroup::Stroke), "Stroke colour, #010203");
    expectName(menuButton(StyleGroup::Opacity), "Opacity, 50 %");
    expectName(menuButton(StyleGroup::Fill), "Fill, None");
    shapes.fill = std::optional<Color>(Color(0xff040506U));
    setState(shapes);
    expectName(menuButton(StyleGroup::Fill), "Fill, #040506, 100 %");

    StyleBarState pen = penTool();
    setState(pen);
    expectName(menuButton(StyleGroup::Fill), "Fill, Off");
    pen.strokeFilled = true;
    setState(pen);
    expectName(menuButton(StyleGroup::Fill), "Fill, 50 %");

    setState(arrows());
    expectName(menuButton(StyleGroup::Heads), "Start head, None");
}

TEST_F(StyleBarTest, HighlightTogglesTheLastColorAndPicksOthers) {
    setState(textEditorState());
    GtkWidget* group = bar->groupWidget(StyleGroup::TextColor);
    auto* toggle = GTK_TOGGLE_BUTTON(findByName(group, "styleBarHighlight"));
    auto* arrow = GTK_MENU_BUTTON(findByName(group, "styleBarHighlightColors"));
    ASSERT_NE(toggle, nullptr);
    ASSERT_NE(arrow, nullptr);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(GTK_WIDGET(toggle)), "Highlight (Ctrl+Shift+H)");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(GTK_WIDGET(arrow)), "Highlight colors");
    auto* value = GTK_STACK(gtk_button_get_child(GTK_BUTTON(toggle)));

    // One click applies the color used last, the next one removes the highlight
    EXPECT_FALSE(gtk_toggle_button_get_active(toggle));
    g_signal_emit_by_name(toggle, "clicked");
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.textHighlight);
    EXPECT_EQ(*source.lastEdit.textHighlight, Color(0x80ffe066U));
    auto on = textEditorState();
    on.textHighlight = std::optional<Color>(Color(0x808ce99aU));
    setState(on);
    EXPECT_TRUE(gtk_toggle_button_get_active(toggle));
    EXPECT_EQ(source.applyCount, 1) << "showing a state is no edit";
    g_signal_emit_by_name(toggle, "clicked");
    ASSERT_EQ(source.applyCount, 2);
    ASSERT_TRUE(source.lastEdit.textHighlight);
    EXPECT_FALSE(*source.lastEdit.textHighlight);

    // Mixed: neither on nor off, and a click highlights everything
    auto mixed = textEditorState();
    mixed.textHighlight.reset();
    setState(mixed);
    EXPECT_STREQ(gtk_stack_get_visible_child_name(value), "mixed");
    EXPECT_FALSE(gtk_toggle_button_get_active(toggle));
    g_signal_emit_by_name(toggle, "clicked");
    ASSERT_TRUE(*source.lastEdit.textHighlight);

    // The six presets, the one in use marked; they keep the text readable by being translucent
    setState(on);
    EXPECT_STREQ(gtk_stack_get_visible_child_name(value), "chip");
    gtk_menu_button_popup(arrow);
    pump(60);
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(arrow));
    std::vector<GtkWidget*> swatches;
    collectWithClass(popover, "style-bar-swatch", swatches);
    ASSERT_EQ(swatches.size(), 6u);
    EXPECT_STREQ(gtk_widget_get_tooltip_text(swatches[0]), "Yellow highlight");
    EXPECT_FALSE(gtk_widget_has_css_class(swatches[0], "selected"));
    EXPECT_TRUE(gtk_widget_has_css_class(swatches[1], "selected"));
    g_signal_emit_by_name(swatches[2], "clicked");
    pump(20);
    ASSERT_TRUE(*source.lastEdit.textHighlight);
    EXPECT_EQ(**source.lastEdit.textHighlight, Color(116, 192, 252, 0x80));
    EXPECT_FALSE(gtk_widget_get_visible(popover));

    g_signal_emit_by_name(findByName(popover, "styleBarNoHighlight"), "clicked");
    ASSERT_TRUE(source.lastEdit.textHighlight);
    EXPECT_FALSE(*source.lastEdit.textHighlight);

    // Only for text: the label of a selected shape has the color alone
    setState(labelled());
    EXPECT_FALSE(gtk_widget_is_visible(GTK_WIDGET(toggle)));
    EXPECT_TRUE(gtk_widget_get_visible(findByName(group, "styleBarTextColor")));
}

TEST_F(StyleBarTest, NonEditingLabelledShapeHidesFontFamilyAndJustify) {
    setState(labelled());
    EXPECT_TRUE(groupVisible("font"));
    EXPECT_FALSE(groupVisible("textStyle"));
    EXPECT_TRUE(groupVisible("textColor"));
    EXPECT_TRUE(groupVisible("textAlign"));
    EXPECT_FALSE(gtk_widget_get_visible(findByName(bar->groupWidget(StyleGroup::Font), "styleBarFontFamily")));
    EXPECT_FALSE(gtk_widget_get_visible(findByName(bar->groupWidget(StyleGroup::TextAlign), "styleBarTextJustify")));
}

TEST_F(StyleBarTest, DirectButtonsNeverStealClickFocus) {
    setState(textEditorState());
    std::vector<GtkWidget*> buttons;
    collectButtons(findByName(GTK_WIDGET(slot), "styleBarRow"), buttons);
    ASSERT_FALSE(buttons.empty());
    for (GtkWidget* b: buttons) {
        EXPECT_FALSE(gtk_widget_get_focus_on_click(b)) << gtk_widget_get_name(b);
    }
}

TEST_F(StyleBarTest, OrderGroupHasFourButtons) {
    setState(rectangles());
    std::vector<GtkWidget*> buttons;
    collectButtons(bar->groupWidget(StyleGroup::Order), buttons);
    ASSERT_EQ(buttons.size(), 4u);
    g_signal_emit_by_name(buttons[0], "clicked");
    pump(20);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.order.has_value());
    EXPECT_EQ(*source.lastEdit.order, OrderChange::BringToFront);
}

namespace {
struct AlignPanel {
    explicit AlignPanel(GtkWidget* group) {
        collectButtons(group, all);
        // The menu button and the button inside it come first
        std::erase_if(all, [&](GtkWidget* b) { return b == all[0] || gtk_widget_get_parent(b) == all[0]; });
    }
    /// Left, center, right, top, middle, bottom, both, across, down, to the selection, to the page
    std::vector<GtkWidget*> all;

    std::string usable() const {
        std::string s;
        for (GtkWidget* b: all) {
            s += gtk_widget_get_sensitive(b) ? '+' : '-';
        }
        return s;
    }
};

StyleBarState withAlign(xoj::align::AlignOffer offer) {
    StyleBarState st = rectangles();
    st.align = std::move(offer);
    finalizeGroups(st);
    return st;
}
}  // namespace

TEST_F(StyleBarTest, AlignPanelAsksForWhatIsOffered) {
    using xoj::align::AlignEdge;
    using xoj::align::AlignTo;
    using xoj::align::SpaceAxis;
    setState(rectangles());
    EXPECT_FALSE(groupVisible("align"));
    setState(
            withAlign({.align = true, .space = true, .targets = {AlignTo::SELECTION, AlignTo::CHOSEN, AlignTo::PAGE}}));
    EXPECT_TRUE(groupVisible("align"));
    for (GtkWidget* group: {bar->groupWidget(StyleGroup::Align), bar->menuGroupWidget(StyleGroup::Align)}) {
        const AlignPanel panel(group);
        ASSERT_EQ(panel.all.size(), 12U);
        EXPECT_EQ(panel.usable(), "++++++++++++");
        EXPECT_TRUE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel.all[9])));
        const std::vector<xoj::align::AlignCommand> commands{AlignEdge::LEFT, AlignEdge::CENTER, AlignEdge::RIGHT,
                                                             AlignEdge::TOP,  AlignEdge::MIDDLE, AlignEdge::BOTTOM,
                                                             AlignEdge::BOTH, SpaceAxis::ACROSS, SpaceAxis::DOWN,
                                                             AlignTo::CHOSEN, AlignTo::PAGE};
        for (size_t i = 0; i < commands.size(); ++i) {
            source.lastEdit = {};
            GtkWidget* b = panel.all[i < 9 ? i : i + 1];
            if (GTK_IS_TOGGLE_BUTTON(b)) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), true);
            } else {
                g_signal_emit_by_name(b, "clicked");
            }
            EXPECT_EQ(source.lastEdit.align, commands[i]) << i;
            EXPECT_NE(gtk_widget_get_tooltip_text(b), nullptr) << i;
        }
        setState(source.st);  // the source kept the selection as target
        EXPECT_TRUE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel.all[9])));
    }
}

TEST_F(StyleBarTest, AlignPanelSaysWhatCannotBeUsed) {
    using xoj::align::AlignTo;
    const AlignPanel panel(bar->groupWidget(StyleGroup::Align));
    GtkWidget* notes = findByName(bar->groupWidget(StyleGroup::Align), "styleBarAlignNotes");
    ASSERT_NE(notes, nullptr);
    const auto tooltip = [&](size_t i) { return std::string(gtk_widget_get_tooltip_text(panel.all[i])); };

    // Two objects
    setState(withAlign({.align = true, .targets = {AlignTo::SELECTION, AlignTo::PAGE}}));
    EXPECT_EQ(panel.usable(), "+++++++--+-+");
    EXPECT_EQ(tooltip(7), "Space Evenly Across (Alt+Shift+H)\nNeeds three objects");
    EXPECT_FALSE(gtk_widget_get_visible(notes));
    // One
    setState(withAlign({.align = true,
                        .targets = {AlignTo::PAGE},
                        .target = AlignTo::PAGE,
                        .notes = {"One object is aligned to the page.", "3 strokes count as 1 object."}}));
    EXPECT_EQ(panel.usable(), "+++++++----+");
    EXPECT_TRUE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel.all[11])));
    EXPECT_TRUE(gtk_widget_get_visible(notes));
    EXPECT_EQ(labelText(notes), "One object is aligned to the page.\n3 strokes count as 1 object.");
    // None: the button is there, and says why
    setState(withAlign({.notes = {"Attached arrows follow their shapes."}}));
    EXPECT_TRUE(groupVisible("align"));
    EXPECT_EQ(panel.usable(), "------------");
    EXPECT_FALSE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel.all[9])));
    EXPECT_FALSE(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(panel.all[11])));
    // Three again
    setState(withAlign({.align = true, .space = true, .targets = {AlignTo::SELECTION, AlignTo::PAGE}}));
    EXPECT_EQ(tooltip(7), "Space Evenly Across (Alt+Shift+H)");
    EXPECT_FALSE(gtk_widget_get_visible(notes));
    EXPECT_EQ(source.applyCount, 0) << "showing a state asks for nothing";
}

TEST_F(StyleBarTest, AlignPanelClosesToTheCanvasAndHasItsIcons) {
    int focused = 0;
    bar->setFocusCanvasCallback([&]() { ++focused; });
    setState(withAlign({.align = true}));
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Align), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    gtk_menu_button_popup(button);
    pump(50);
    ASSERT_TRUE(gtk_widget_get_visible(GTK_WIDGET(gtk_menu_button_get_popover(button))));
    // The same objects at another place: it stays
    setState(withAlign({.align = true, .space = true}));
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(gtk_menu_button_get_popover(button))));
    gtk_menu_button_popdown(button);
    pump(50);
    EXPECT_EQ(focused, 1);

    // Each set has them for light and dark
    for (const char* set: {"iconsColor-light", "iconsColor-dark", "iconsLucide-light", "iconsLucide-dark"}) {
        for (const char* icon: {"align-left", "align-center", "align-right", "align-top", "align-middle",
                                "align-bottom", "align-both", "space-across", "space-down"}) {
            EXPECT_TRUE(fs::exists(fs::path(PROJECT_SOURCE_DIR) / "ui" / set / "hicolor/scalable/actions" /
                                   ("xopp-" + std::string(icon) + "-symbolic.svg")))
                    << set << " " << icon;
        }
    }
}

/// The first click on the canvas is not lost to closing it
TEST_F(StyleBarTest, AlignPopoverStaysUntilTheKeyboardGoesElsewhere) {
    int focused = 0;
    bar->setFocusCanvasCallback([&]() { ++focused; });
    setState(withAlign({.align = true}));
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Align), GTK_TYPE_MENU_BUTTON));
    GtkPopover* popover = gtk_menu_button_get_popover(button);
    EXPECT_FALSE(gtk_popover_get_autohide(popover));
    GtkWidget* entry = gtk_entry_new();
    gtk_box_append(GTK_BOX(gtk_window_get_child(GTK_WINDOW(window))), entry);
    for (int i = 0; i < 2; ++i) {
        gtk_menu_button_popup(button);
        pump(50);
        ASSERT_TRUE(gtk_widget_get_visible(GTK_WIDGET(popover)));
        GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(window));
        ASSERT_NE(focus, nullptr);
        EXPECT_TRUE(gtk_widget_is_ancestor(focus, GTK_WIDGET(popover))) << "it gets the keyboard as any other";
        gtk_widget_grab_focus(entry);
        pump(50);
        EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(popover)));
        GtkWidget* after = gtk_window_get_focus(GTK_WINDOW(window));
        EXPECT_TRUE(after && gtk_widget_is_ancestor(after, entry)) << "the keyboard stays there";
        EXPECT_EQ(focused, 0);
    }
    setState(StyleBarState{});
}

TEST_F(StyleBarTest, LinkButtonShowsWhetherThereIsALink) {
    StyleBarState st = rectangles();
    st.link = LinkTargetPtr{};
    setState(st);
    std::vector<GtkWidget*> buttons;
    collectButtons(bar->groupWidget(StyleGroup::Link), buttons);
    ASSERT_EQ(buttons.size(), 1u);
    EXPECT_STREQ(gtk_actionable_get_action_name(GTK_ACTIONABLE(buttons[0])), "win.edit-link");
    const auto marked = [&]() { return (gtk_widget_get_state_flags(buttons[0]) & GTK_STATE_FLAG_CHECKED) != 0; };
    EXPECT_FALSE(marked());
    st.link = std::make_shared<UrlTarget>("https://example.org");
    setState(st);
    EXPECT_TRUE(marked());
    st.link.reset();  // some have one, or they differ
    setState(st);
    EXPECT_TRUE(marked());
    setState(penTool());
    EXPECT_FALSE(groupVisible("link"));
}

TEST_F(StyleBarTest, OverflowMovesLowestPriorityGroups) {
    setState(rectangles());
    GtkWidget* row = findByName(GTK_WIDGET(slot), "styleBarRow");
    ASSERT_NE(row, nullptr);
    GtkWidget* more = bar->moreButton();
    ASSERT_NE(more, nullptr);

    int minWidth = 0;
    int natWidth = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_HORIZONTAL, -1, &minWidth, &natWidth, nullptr, nullptr);
    EXPECT_LT(minWidth, 120);

    allocateRow(row, 1100);
    EXPECT_FALSE(inRow(more));
    for (StyleGroup g: {StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width, StyleGroup::LineStyle,
                        StyleGroup::Corners, StyleGroup::Opacity, StyleGroup::Link, StyleGroup::Order}) {
        EXPECT_TRUE(inRow(bar->groupWidget(g))) << static_cast<int>(g);
        EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(g))) << static_cast<int>(g);
    }

    allocateRow(row, 320);
    EXPECT_TRUE(inRow(more));
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::Stroke)));
    for (StyleGroup g: {StyleGroup::Opacity, StyleGroup::Order}) {
        EXPECT_FALSE(inRow(bar->groupWidget(g))) << static_cast<int>(g);
        EXPECT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(g))) << static_cast<int>(g);
    }

    // Pen overflows DrawingMode into the "⋯" menu at narrow widths
    setState(penTool());
    allocateRow(row, 1100);
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::DrawingMode)));
    EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::DrawingMode)));
    allocateRow(row, 280);
    EXPECT_TRUE(inRow(more));
    EXPECT_FALSE(inRow(bar->groupWidget(StyleGroup::DrawingMode)));
    EXPECT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::DrawingMode)));
    allocateRow(row, 1100);
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::DrawingMode)));
    EXPECT_EQ(source.applyCount, 0);
}

// At every width: the first groups are in the row, the others in the menu, both in the order of the state
TEST_F(StyleBarTest, GroupsMoveIntoTheMenuOneByOneFromTheLast) {
    const auto barX = [this](GtkWidget* w) {
        graphene_rect_t r;
        EXPECT_TRUE(gtk_widget_compute_bounds(w, findByName(GTK_WIDGET(slot), "styleBarRow"), &r));
        return r.origin.x;
    };
    for (const GtkTextDirection direction: {GTK_TEXT_DIR_LTR, GTK_TEXT_DIR_RTL}) {
        for (const StyleBarState& st:
             {rectangles(), arrows(), labelled(), penTool(), eraserTool(), textEditorState()}) {
            setState(st);
            GtkWidget* row = findByName(GTK_WIDGET(slot), "styleBarRow");
            gtk_widget_set_direction(row, direction);
            size_t before = st.groups.size();
            std::vector<size_t> counts;
            for (int width = 1400; width >= 60; width -= 10) {
                SCOPED_TRACE("group " + std::to_string(static_cast<int>(st.groups[0])) + ", width " +
                             std::to_string(width));
                allocateRow(row, width);
                size_t fitting = 0;
                while (fitting < st.groups.size() && inRow(bar->groupWidget(st.groups[fitting]))) {
                    ++fitting;
                }
                ASSERT_LE(fitting, before);
                if (fitting != before) {
                    counts.push_back(fitting);
                }
                before = fitting;
                ASSERT_EQ(inRow(bar->moreButton()), fitting < st.groups.size());
                for (size_t i = 0; i < STYLE_GROUP_COUNT; ++i) {
                    const auto group = static_cast<StyleGroup>(i);
                    const auto at = std::find(st.groups.begin(), st.groups.end(), group);
                    const bool applies = at != st.groups.end();
                    const bool fits = applies && static_cast<size_t>(at - st.groups.begin()) < fitting;
                    ASSERT_EQ(inRow(bar->groupWidget(group)), fits) << i;
                    ASSERT_EQ(gtk_widget_get_visible(bar->menuGroupWidget(group)), applies && !fits) << i;
                }
                for (size_t i = 1; i < fitting; ++i) {
                    const float left = barX(bar->groupWidget(st.groups[i - 1]));
                    const float right = barX(bar->groupWidget(st.groups[i]));
                    ASSERT_EQ(left < right, direction == GTK_TEXT_DIR_LTR);
                }
            }
            // The first step may take two groups, because "..." needs room itself
            for (size_t i = 1; i < counts.size(); ++i) {
                EXPECT_EQ(counts[i], counts[i - 1] - 1);
            }
            EXPECT_EQ(before, 0U) << "at 60 pixels only the menu is left";
            std::vector<GtkWidget*> entries;
            collectWithClass(findFirst(bar->moreButton(), GTK_TYPE_POPOVER), "style-bar-menu-entry", entries);
            std::vector<GtkWidget*> expected;
            for (size_t i = 0; i < STYLE_GROUP_COUNT; ++i) {
                expected.push_back(bar->menuGroupWidget(static_cast<StyleGroup>(i)));
            }
            EXPECT_EQ(entries, expected);
        }
    }
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, ChangingTheTargetLeavesNoHandlersAndWidgetsBehind) {
    const auto widgets = [](auto&& self, GtkWidget* root) -> size_t {
        size_t n = 1;
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            n += self(self, c);
        }
        return n;
    };
    const auto openAndClose = [this](StyleGroup group) {
        auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(group), GTK_TYPE_MENU_BUTTON));
        ASSERT_NE(button, nullptr);
        gtk_menu_button_popup(button);
        pump(0);
    };
    size_t key = 100;
    const auto round = [&] {
        for (StyleBarState st: {rectangles(), arrows(), labelled(), penTool(), highlighterTool(), textEditorState()}) {
            st.targetKey = ++key;
            source.st = st;
            bar->refresh();
            pump(0);
            openAndClose(st.showStroke ? StyleGroup::Stroke : StyleGroup::TextColor);  // the next target closes it
        }
        source.st = StyleBarState{};
        bar->refresh();
        pump(0);
    };
    round();
    const size_t handlersBefore = bar->handlerCount();
    const size_t widgetsBefore = widgets(widgets, GTK_WIDGET(slot));
    EXPECT_GT(handlersBefore, 0U);
    EXPECT_GT(widgetsBefore, 500U) << "the popovers count as well";
    for (int i = 0; i < 10; ++i) {
        round();
    }
    EXPECT_EQ(bar->handlerCount(), handlersBefore);
    EXPECT_EQ(widgets(widgets, GTK_WIDGET(slot)), widgetsBefore);
    EXPECT_EQ(source.applyCount, 0);
}

// Groups which come and go, more of them than the bar has today
TEST_F(StyleBarTest, TheRowTakesGroupsInAndOut) {
    bar.reset();
    GtkWidget* row = xoj_style_row_box_new();
    gtk_window_set_child(GTK_WINDOW(window), row);
    auto* box = XOJ_STYLE_ROW_BOX(row);
    GtkWidget* more = gtk_button_new();
    gtk_widget_set_size_request(more, 40, -1);
    xoj_style_row_box_set_more(box, more);
    std::vector<GtkWidget*> groups;
    const auto append = [&] {
        GtkWidget* group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(group, 50, 20);
        xoj_style_row_box_append_group(box, group);
        groups.push_back(group);
    };
    int notified = 0;
    xoj_style_row_box_set_overflow_callback(box, [&] { ++notified; });
    const auto expectSplitAt = [&](size_t fitting) {
        for (size_t i = 0; i < groups.size(); ++i) {
            EXPECT_EQ(inRow(groups[i]), i < fitting) << i;
        }
        const auto first = groups.begin() + static_cast<std::ptrdiff_t>(fitting);
        EXPECT_EQ(xoj_style_row_box_get_overflow(box), std::vector<GtkWidget*>(first, groups.end()));
        EXPECT_EQ(inRow(more), fitting < groups.size());
    };
    for (int i = 0; i < 40; ++i) {
        append();
    }
    allocateRow(row, 10000);
    expectSplitAt(40);
    EXPECT_EQ(notified, 0);
    allocateRow(row, 45);
    expectSplitAt(0);
    EXPECT_EQ(notified, 1);

    // The first, one in the middle and the last. The separators go with them
    for (const size_t at: {size_t{0}, size_t{20}, size_t{37}}) {
        xoj_style_row_box_remove_group(box, groups[at]);
        groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(at));
        EXPECT_EQ(xoj_style_row_box_get_overflow(box), groups) << "at once, not only after the next allocation";
    }
    allocateRow(row, 10000);
    expectSplitAt(37);
    const auto children = [row] {
        size_t n = 0;
        for (GtkWidget* c = gtk_widget_get_first_child(row); c; c = gtk_widget_get_next_sibling(c)) {
            ++n;
        }
        return n;
    };
    EXPECT_EQ(children(), 37U * 2 + 2) << "a separator each, also for the first since another one was before it";
    while (!groups.empty()) {
        xoj_style_row_box_remove_group(box, groups.back());
        groups.pop_back();
    }
    EXPECT_EQ(children(), 2U);
    allocateRow(row, 45);
    append();
    append();
    allocateRow(row, 10000);
    expectSplitAt(2);
    EXPECT_GT(xoj_style_row_box_content_natural_width(box), 100) << "with a separator";
}

TEST_F(StyleBarTest, AGroupTakesEverythingOfItAway) {
    const auto liveWidgets = [this] {
        const auto count = [](auto&& self, GtkWidget* root) -> size_t {
            size_t n = 1;
            for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
                n += self(self, c);
            }
            return n;
        };
        return count(count, GTK_WIDGET(slot));
    };
    setState(rectangles());
    const size_t handlers = bar->handlerCount();
    // The first group of the row has no separator until it comes behind another one
    StyleBarTestPeer::remove(*bar, StyleGroup::Stroke);
    StyleBarTestPeer::add(*bar, StyleGroup::Stroke);
    setState(rectangles());
    const size_t widgets = liveWidgets();
    for (const StyleGroup group: {StyleGroup::Fill, StyleGroup::Opacity, StyleGroup::Stroke, StyleGroup::LineStyle}) {
        StyleBarTestPeer::remove(*bar, group);
        EXPECT_EQ(bar->groupWidget(group), nullptr);
        EXPECT_EQ(bar->menuGroupWidget(group), nullptr);
        pump(10);
        EXPECT_LT(bar->handlerCount(), handlers);
        EXPECT_LT(liveWidgets(), widgets);
        setState(arrows());
        setState(rectangles());
        StyleBarTestPeer::add(*bar, group);
        setState(rectangles());
        EXPECT_TRUE(gtk_widget_get_visible(bar->groupWidget(group)));
        EXPECT_EQ(bar->handlerCount(), handlers);
        EXPECT_EQ(liveWidgets(), widgets);
    }
    // They work, and are the last ones now
    std::vector<GtkToggleButton*> styles;
    collectToggles(bar->groupWidget(StyleGroup::LineStyle), styles);
    ASSERT_EQ(styles.size(), 4U);
    gtk_toggle_button_set_active(styles[1], true);
    ASSERT_EQ(source.applyCount, 1);
    EXPECT_TRUE(source.lastEdit.lineStyle.has_value());
    GtkWidget* row = findByName(GTK_WIDGET(slot), "styleBarRow");
    allocateRow(row, 300);
    EXPECT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::LineStyle)));
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::Width)));
}

TEST_F(StyleBarTest, AGroupGoesWithItsOpenPopoverAndAValueNotStored) {
    int canvas = 0;
    bar->setFocusCanvasCallback([&canvas] { ++canvas; });
    setState(rectangles());
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    gtk_menu_button_popup(button);
    pump(50);
    xoj::util::GObjectSPtr<GtkWidget> popover(GTK_WIDGET(gtk_menu_button_get_popover(button)), xoj::util::ref);
    ASSERT_TRUE(gtk_widget_get_visible(popover.get()));
    xoj::util::GObjectSPtr<GtkWidget> range(findFirst(popover.get(), GTK_TYPE_RANGE), xoj::util::ref);
    ASSERT_TRUE(gtk_widget_grab_focus(range.get()));

    // In a handler of its own, as when a script answers to the change: the function goes on to its end
    source.onApply = [this] { StyleBarTestPeer::remove(*bar, StyleGroup::Opacity); };
    gtk_range_set_value(GTK_RANGE(range.get()), 40);
    EXPECT_EQ(source.applyCount, 1);
    source.onApply = {};
    EXPECT_FALSE(gtk_widget_get_visible(popover.get()));
    EXPECT_EQ(canvas, 1) << "the keyboard goes back to the canvas";

    // Whoever still holds a widget cannot reach the bar through it
    gtk_range_set_value(GTK_RANGE(range.get()), 70);
    g_signal_emit_by_name(popover.get(), "closed");
    pump(50);
    EXPECT_EQ(source.applyCount, 1);
    EXPECT_EQ(bar->groupWidget(StyleGroup::Opacity), nullptr);
    bar.reset();
    gtk_range_set_value(GTK_RANGE(range.get()), 20);
    EXPECT_EQ(source.applyCount, 1);
}

TEST_F(StyleBarTest, CanTargetFollowsRevealStateImmediately) {
    setState(StyleBarState{});
    EXPECT_FALSE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_FALSE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(revealer)));

    setState(rectangles(1));
    EXPECT_TRUE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_TRUE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(revealer)));

    setState(StyleBarState{});
    EXPECT_FALSE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_FALSE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(revealer)));
}

TEST_F(StyleBarTest, SwatchPopoverDoesNotGrowHandlers) {
    setState(rectangles());
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Stroke), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    auto openClose = [&]() {
        gtk_menu_button_popup(button);
        pump(50);
        gtk_popover_popdown(gtk_menu_button_get_popover(button));
        pump(30);
    };
    openClose();
    const size_t handlers = bar->handlerCount();
    for (int i = 0; i < 5; ++i) {
        openClose();
    }
    EXPECT_EQ(bar->handlerCount(), handlers);
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, AHeldSliderStoresItsPlaceWhenItsPopoverCloses) {
    setState(rectangles());
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    auto* range = GTK_RANGE(findFirst(GTK_WIDGET(gtk_menu_button_get_popover(button)), GTK_TYPE_RANGE));
    const auto showOpacity = [this](double opacity) {
        auto st = rectangles();
        st.opacity = opacity;
        setState(st);
    };
    gtk_menu_button_popup(button);
    pump(50);
    StyleBarTestPeer::hold(*bar, range, true);
    gtk_range_set_value(range, 50);
    EXPECT_EQ(source.applyCount, 0);
    gtk_popover_popdown(gtk_menu_button_get_popover(button));
    EXPECT_EQ(source.applyCount, 1);
    EXPECT_EQ(source.lastEdit.opacity, 0.5);
    showOpacity(0.7);
    EXPECT_DOUBLE_EQ(gtk_range_get_value(range), 70);

    // What comes while it is held waits until it is let go
    StyleBarTestPeer::hold(*bar, range, true);
    showOpacity(0.2);
    EXPECT_DOUBLE_EQ(gtk_range_get_value(range), 70);
    StyleBarTestPeer::hold(*bar, range, false);
    EXPECT_DOUBLE_EQ(gtk_range_get_value(range), 20);
    EXPECT_EQ(source.applyCount, 1);
}

TEST_F(StyleBarTest, SyncShowsExactSliderValue) {
    auto st = rectangles();
    st.opacity = 0.37;
    setState(st);
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(button));
    GtkWidget* range = findFirst(popover, GTK_TYPE_RANGE);
    ASSERT_NE(range, nullptr);
    EXPECT_DOUBLE_EQ(gtk_range_get_value(GTK_RANGE(range)), 37.0);
    EXPECT_FALSE(gtk_widget_has_css_class(range, "marks-before"));
    EXPECT_FALSE(gtk_widget_has_css_class(range, "marks-after"));
    std::vector<GtkWidget*> valueLabels;
    collectWithClass(popover, "style-bar-opacity-value", valueLabels);
    ASSERT_EQ(valueLabels.size(), 1u);
    EXPECT_STREQ(gtk_label_get_text(GTK_LABEL(valueLabels[0])), "37 %");
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, DestroyWithOpenOverflowMenu) {
    setState(rectangles());
    adw_clamp_set_maximum_size(clamp, 320);
    adw_clamp_set_tightening_threshold(clamp, 320);
    pump(100);
    ASSERT_TRUE(inRow(bar->moreButton()));
    gtk_menu_button_popup(GTK_MENU_BUTTON(bar->moreButton()));
    pump(100);
    auto* opacity = GTK_MENU_BUTTON(findFirst(bar->menuGroupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(opacity, nullptr);
    gtk_menu_button_popup(opacity);
    pump(100);
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(gtk_menu_button_get_popover(opacity))));
    bar.reset();
    pump(50);
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, ListenerUnsubscribesOnDestruction) {
    EXPECT_TRUE(static_cast<bool>(source.listener));
    bar.reset();
    EXPECT_FALSE(static_cast<bool>(source.listener));
}

TEST_F(StyleBarTest, PathGroupTogglesAndHandlesMixedState) {
    setState(arrows());
    GtkWidget* pathGroup = bar->groupWidget(StyleGroup::Path);
    ASSERT_NE(pathGroup, nullptr);
    std::vector<GtkToggleButton*> toggles;
    collectToggles(pathGroup, toggles);
    ASSERT_EQ(toggles.size(), 2u);
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[0]));
    EXPECT_TRUE(gtk_toggle_button_get_active(toggles[1]));

    gtk_toggle_button_set_active(toggles[0], true);
    pump(50);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.pathMode.has_value());
    EXPECT_EQ(*source.lastEdit.pathMode, PathMode::Sharp);

    auto mixed = arrows();
    mixed.pathMode.reset();
    setState(mixed);
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[0]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[1]));
}

TEST_F(StyleBarTest, TextAlignAndJustifyAreMutuallyExclusive) {
    auto st = textEditorState();
    st.textAlignment = TextAlignment::LEFT;
    st.textJustify = true;
    setState(st);

    GtkWidget* alignGroup = bar->groupWidget(StyleGroup::TextAlign);
    ASSERT_NE(alignGroup, nullptr);
    std::vector<GtkToggleButton*> toggles;
    collectToggles(alignGroup, toggles);
    ASSERT_EQ(toggles.size(), 4u);  // Left, Center, Right, Justify

    // When textJustify == true, ONLY Justify is active (never dual-active with Left).
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[0]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[1]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[2]));
    EXPECT_TRUE(gtk_toggle_button_get_active(toggles[3]));

    // Clicking Center exits Justify and sets alignment to CENTER in one edit.
    gtk_toggle_button_set_active(toggles[1], true);
    pump(50);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.textAlignment.has_value());
    EXPECT_EQ(*source.lastEdit.textAlignment, TextAlignment::CENTER);
    ASSERT_TRUE(source.lastEdit.textJustify.has_value());
    EXPECT_FALSE(*source.lastEdit.textJustify);

    // Syncing non-justified CENTER lights ONLY Center.
    st.textAlignment = TextAlignment::CENTER;
    st.textJustify = false;
    setState(st);
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[0]));
    EXPECT_TRUE(gtk_toggle_button_get_active(toggles[1]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[2]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[3]));

    // Mixed justify state clears all four buttons.
    st.textJustify.reset();
    setState(st);
    for (auto* b: toggles) {
        EXPECT_FALSE(gtk_toggle_button_get_active(b));
    }

    // Without showTextJustify (shape label), Justify is hidden and alignment edit omits textJustify.
    auto labelSt = labelled();
    labelSt.textAlignment = TextAlignment::RIGHT;
    setState(labelSt);
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(toggles[3])));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[0]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[1]));
    EXPECT_TRUE(gtk_toggle_button_get_active(toggles[2]));
    EXPECT_FALSE(gtk_toggle_button_get_active(toggles[3]));

    source.applyCount = 0;
    source.lastEdit = StyleEdit{};
    gtk_toggle_button_set_active(toggles[0], true);
    pump(50);
    ASSERT_EQ(source.applyCount, 1);
    ASSERT_TRUE(source.lastEdit.textAlignment.has_value());
    EXPECT_EQ(*source.lastEdit.textAlignment, TextAlignment::LEFT);
    EXPECT_FALSE(source.lastEdit.textJustify.has_value());
}

TEST_F(StyleBarTest, SlideDownTransitionDisablesTargetingImmediatelyAndHidesAfterCompletion) {
    bar.reset();
    gtk_revealer_set_transition_type(revealer, GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(revealer, 180);
    FakeSource activeSource;
    auto activeBar =
            std::make_unique<StyleBar>(revealer, slot, &activeSource, [this]() -> const Palette& { return *palette; });
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(revealer)));
    EXPECT_FALSE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));

    activeSource.st = rectangles(1);
    activeBar->refresh();
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(revealer)));
    EXPECT_TRUE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));
    EXPECT_TRUE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_TRUE(waitFor([this] { return gtk_revealer_get_child_revealed(revealer); }));

    activeSource.st = StyleBarState{};
    activeBar->refresh();
    // Targeting is disabled immediately so clicks pass straight through during slide-out
    EXPECT_FALSE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_FALSE(gtk_widget_get_can_target(GTK_WIDGET(revealer)));
    EXPECT_TRUE(waitFor([this] {
        return !gtk_revealer_get_child_revealed(revealer) && !gtk_widget_get_visible(GTK_WIDGET(revealer));
    }));
}

TEST_F(StyleBarTest, ClickingActiveRadioToggleKeepsItActive) {
    auto st = textEditorState();
    st.textAlignment = TextAlignment::CENTER;
    st.textJustify = false;
    setState(st);

    GtkWidget* alignGroup = bar->groupWidget(StyleGroup::TextAlign);
    ASSERT_NE(alignGroup, nullptr);
    std::vector<GtkToggleButton*> toggles;
    collectToggles(alignGroup, toggles);
    ASSERT_EQ(toggles.size(), 4u);
    ASSERT_TRUE(gtk_toggle_button_get_active(toggles[1]));

    // Simulate clicking the already-active Center toggle off.
    gtk_toggle_button_set_active(toggles[1], false);
    pump(50);
    EXPECT_TRUE(gtk_toggle_button_get_active(toggles[1]));
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(StyleBarTest, ColorCaptionSwitchesForLatexColorOnlyLabel) {
    auto findFirstLabel = [](GtkWidget* root, auto&& self) -> GtkLabel* {
        if (GTK_IS_LABEL(root)) {
            return GTK_LABEL(root);
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkLabel* lbl = self(c, self)) {
                return lbl;
            }
        }
        return nullptr;
    };

    StyleBarState latexTool;
    latexTool.kind = ContextKind::Tool;
    latexTool.targetKey = 25;
    latexTool.count = 1;
    latexTool.showStroke = true;
    latexTool.colorOnlyLabel = true;
    latexTool.color = Color(0xff000000U);
    finalizeGroups(latexTool);
    setState(latexTool);

    GtkWidget* strokeGroup = bar->groupWidget(StyleGroup::Stroke);
    ASSERT_NE(strokeGroup, nullptr);
    GtkLabel* cap = findFirstLabel(strokeGroup, findFirstLabel);
    ASSERT_NE(cap, nullptr);
    EXPECT_STREQ(gtk_label_get_text(cap), "Color");

    setState(penTool());
    cap = findFirstLabel(strokeGroup, findFirstLabel);
    ASSERT_NE(cap, nullptr);
    EXPECT_STREQ(gtk_label_get_text(cap), "Stroke");
}

TEST_F(StyleBarTest, MainUiShadowMarginsLiveInsideRevealer) {
    const fs::path mainUiPath = fs::path(PROJECT_SOURCE_DIR) / "ui" / "main.ui";
    GtkBuilder* builder = gtk_builder_new_from_file(mainUiPath.c_str());
    ASSERT_NE(builder, nullptr);
    auto* uiRevealer = GTK_WIDGET(gtk_builder_get_object(builder, "styleBarRevealer"));
    auto* uiSlot = GTK_WIDGET(gtk_builder_get_object(builder, "styleBarSlot"));
    ASSERT_NE(uiRevealer, nullptr);
    ASSERT_NE(uiSlot, nullptr);

    EXPECT_EQ(gtk_widget_get_margin_start(uiRevealer), 0);
    EXPECT_EQ(gtk_widget_get_margin_end(uiRevealer), 0);
    EXPECT_EQ(gtk_widget_get_margin_top(uiRevealer), 0);
    EXPECT_EQ(gtk_widget_get_margin_bottom(uiRevealer), 0);

    EXPECT_GE(gtk_widget_get_margin_start(uiSlot), 12);
    EXPECT_GE(gtk_widget_get_margin_end(uiSlot), 12);
    EXPECT_EQ(gtk_widget_get_margin_top(uiSlot), 0);
    EXPECT_GE(gtk_widget_get_margin_bottom(uiSlot), 10);

    g_object_unref(builder);
}

TEST_F(StyleBarTest, WidthTransitionSettlesAndDestroyingMidAnimationIsSafe) {
    setState(rectangles());
    GtkWidget* row = findByName(GTK_WIDGET(slot), "styleBarRow");
    ASSERT_NE(row, nullptr);
    auto* rowBox = XOJ_STYLE_ROW_BOX(row);
    EXPECT_EQ(gtk_widget_get_overflow(row), GTK_OVERFLOW_HIDDEN);
    ASSERT_TRUE(waitFor([&]() { return gtk_widget_get_width(row) > 0; }));

    const int rectWidth = xoj_style_row_box_content_natural_width(rowBox);
    ASSERT_GT(rectWidth, 0);

    // Switch to a much narrower context (Eraser) while visible and verify it settles to exact natural width
    setState(eraserTool());
    const int eraserWidth = xoj_style_row_box_content_natural_width(rowBox);
    EXPECT_LT(eraserWidth, rectWidth);
    EXPECT_TRUE(waitFor([&]() { return !xoj_style_row_box_is_animating_width(rowBox); }));
    pump(20);
    int natAfter = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natAfter, nullptr, nullptr);
    xoj_style_row_box_stop_width_animation(rowBox);
    int natIdle = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, &natIdle, nullptr, nullptr);
    EXPECT_EQ(natAfter, natIdle);
    EXPECT_GE(natIdle, eraserWidth);

    // Explicitly start a width animation and destroy StyleBar immediately while in flight
    xoj_style_row_box_animate_width(rowBox, eraserWidth, rectWidth);
    pump(20);
    bar.reset();
    pump(220);
}

// Escape in a colour or font dialog: GTK uses the closed window once more when it reports the result
TEST_F(StyleBarTest, AClosedDialogIsStillThereWhenGtkReportsIt) {
    struct Report {
        bool windowFreed = false;
        bool windowWasThere = false;
        bool made = false;
    };
    const auto closeAndWait = [](Report& report) {
        GListModel* toplevels = gtk_window_get_toplevels();
        // The last window which was opened
        auto* dialog = GTK_WINDOW(g_list_model_get_item(toplevels, g_list_model_get_n_items(toplevels) - 1));
        g_object_unref(dialog);
        g_object_set_data_full(
                G_OBJECT(dialog), "test-freed", &report,
                +[](gpointer data) { static_cast<Report*>(data)->windowFreed = true; });
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_mapped(GTK_WIDGET(dialog)); }));
        gtk_window_close(dialog);
        ASSERT_TRUE(waitFor([&] { return report.made; }));
        EXPECT_TRUE(report.windowWasThere);
        EXPECT_TRUE(waitFor([&] { return report.windowFreed; })) << "and is freed after that";
    };
    const GAsyncReadyCallback note = [](GObject*, GAsyncResult*, gpointer data) {
        auto* report = static_cast<Report*>(data);
        report->windowWasThere = !report->windowFreed;
        report->made = true;
    };

    Report color;
    xoj::util::GObjectSPtr<GtkColorDialog> colorDialog(gtk_color_dialog_new(), xoj::util::adopt);
    gtk_color_dialog_choose_rgba(colorDialog.get(), GTK_WINDOW(window), nullptr, nullptr, note, &color);
    closeAndWait(color);

    Report font;
    xoj::util::GObjectSPtr<GtkFontDialog> fontDialog(gtk_font_dialog_new(), xoj::util::adopt);
    gtk_font_dialog_choose_family(fontDialog.get(), GTK_WINDOW(window), nullptr, nullptr, note, &font);
    closeAndWait(font);
}

TEST_F(StyleBarTest, FontChooserStartsAtTheCurrentFamily) {
    if (gtk_check_version(4, 18, 0)) {
        GTEST_SKIP() << "GTK's font chooser selects the first family of its list and ignores the one it is given";
    }
    // Not the one the dialog starts with by itself (Sans). An alias every system has, with a regular face: GTK does
    // not select a family which has none.
    const std::string stored = "Serif";
    StyleBarState st = textEditorState();
    st.fontFamily = stored;
    // The window is opened with the font which is drawn for the name
    const xoj::fonts::Description named(pango_font_description_from_string(stored.c_str()));
    const std::string wanted = pango_font_description_get_family(xoj::fonts::shownFont(named.get()).get());
    setState(st);
    GtkWidget* familyBtn = findByName(bar->groupWidget(StyleGroup::Font), "styleBarFontFamily");
    ASSERT_NE(familyBtn, nullptr);
    g_signal_emit_by_name(familyBtn, "clicked");

    // GtkFontDialog shows this deprecated chooser, and offers no other way to look into it
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    GtkWindow* dialog = nullptr;
    ASSERT_TRUE(waitFor(
            [&] {
                GListModel* toplevels = gtk_window_get_toplevels();
                for (guint i = 0; i < g_list_model_get_n_items(toplevels); i++) {
                    gpointer w = g_list_model_get_item(toplevels, i);
                    if (GTK_IS_FONT_CHOOSER(w)) {
                        dialog = GTK_WINDOW(w);
                    }
                    g_object_unref(w);
                }
                return dialog != nullptr;
            },
            5));
    std::string selected;
    waitFor(
            [&] {
                PangoFontFamily* family = gtk_font_chooser_get_font_family(GTK_FONT_CHOOSER(dialog));
                selected = family ? pango_font_family_get_name(family) : "";
                return selected == wanted;
            },
            5);
#pragma GCC diagnostic pop
    EXPECT_EQ(selected, wanted);
    gtk_window_close(dialog);  // As the user does. Just destroyed, GtkFontDialog would go on using it
    pump(30);
}
