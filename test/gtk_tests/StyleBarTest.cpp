/*
 * Xournal++
 *
 * GTK tests of the contextual style bar (StyleBar) against a fake StyleBarSource
 *
 * @license GNU GPLv2 or later
 */

#include <cstddef>     // for size_t
#include <functional>  // for function
#include <memory>      // for unique_ptr, make_unique
#include <string>      // for string
#include <utility>     // for move
#include <vector>      // for vector

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/ToolEnums.h"
#include "control/stylebar/StyleBarModel.h"
#include "control/stylebar/StyleBarSource.h"
#include "gui/stylebar/StyleBar.h"
#include "gui/toolbarMenubar/SizeDot.h"
#include "gui/toolbarMenubar/SizeOrFontItem.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "model/LineStyle.h"
#include "model/ShapeTypes.h"
#include "model/TextAlignment.h"
#include "util/Color.h"

#include "filesystem.h"

using namespace xoj::stylebar;

namespace {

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
    }
    void setStateListener(std::function<void()> cb) override { listener = std::move(cb); }
};

StyleBarState rectangles(size_t key = 1) {
    StyleBarState st;
    st.kind = ContextKind::Selection;
    st.targetKey = key;
    st.widthTable = {0.42, 0.85, 1.41, 2.26, 5.67};
    st.count = 2;
    st.hasShapes = true;
    st.shapeCount = 2;
    st.allClosed = true;
    st.allCornered = true;
    st.showStroke = true;
    st.fillMode = FillMode::ShapeColor;
    st.showWidth = true;
    st.showLineStyle = true;
    st.showOpacity = true;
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

void allocateRow(GtkWidget* row, int width) {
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
    EXPECT_NE(findByName(popover, "styleBarNoFill"), nullptr);
    gtk_popover_popdown(GTK_POPOVER(popover));
    pump(30);

    // Switch to Pen (StrokeToggle mode)
    setState(penTool());
    gtk_menu_button_popup(fillBtn);
    pump(60);
    EXPECT_STREQ(gtk_stack_get_visible_child_name(stack), "stroke");
    GtkWidget* filledToggle = findByName(popover, "styleBarStrokeFilled");
    ASSERT_NE(filledToggle, nullptr);
    EXPECT_NE(findByName(popover, "styleBarStrokeFillOpacity"), nullptr);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(filledToggle), true);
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
    int focusRestored = 0;
    bar->setFocusCanvasCallback([&]() { ++focusRestored; });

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
    EXPECT_GE(focusRestored, 1);

    // Linear label hides align/justify
    setState(textEditorState(21, true));
    EXPECT_FALSE(groupVisible("textAlign"));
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
                        StyleGroup::Corners, StyleGroup::Opacity, StyleGroup::Order}) {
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

TEST_F(StyleBarTest, TopInsetFollowsRowVisibility) {
    std::vector<int> deltas;
    bar->setTopInsetListener([&deltas](int d) { deltas.push_back(d); });
    setState(rectangles(1));
    ASSERT_EQ(deltas.size(), 1u);
    EXPECT_GT(deltas[0], 20);
    EXPECT_LT(deltas[0], 80);
    setState(rectangles(2));
    setState(arrows());
    EXPECT_EQ(deltas.size(), 1u);
    setState(StyleBarState{});
    ASSERT_EQ(deltas.size(), 2u);
    EXPECT_EQ(deltas[1], -deltas[0]);
    bar->setAllowed(false);
    setState(rectangles());
    EXPECT_EQ(deltas.size(), 2u);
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

TEST_F(StyleBarTest, SyncShowsExactSliderValue) {
    auto st = rectangles();
    st.opacity = 0.37;
    setState(st);
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    GtkWidget* range = findFirst(GTK_WIDGET(gtk_menu_button_get_popover(button)), GTK_TYPE_RANGE);
    ASSERT_NE(range, nullptr);
    EXPECT_DOUBLE_EQ(gtk_range_get_value(GTK_RANGE(range)), 37.0);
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

TEST_F(StyleBarTest, TopInsetReportedWhenListenerAttachedAfterInitialShow) {
    bar.reset();
    FakeSource activeSource;
    activeSource.st = rectangles(1);
    auto activeBar =
            std::make_unique<StyleBar>(revealer, slot, &activeSource, [this]() -> const Palette& { return *palette; });
    pump(30);

    std::vector<int> firstDeltas;
    activeBar->setTopInsetListener([&firstDeltas](int d) { firstDeltas.push_back(d); });
    ASSERT_EQ(firstDeltas.size(), 1u);
    EXPECT_GT(firstDeltas[0], 0);

    // Replacing the listener unwinds the old one and notifies the new one once (no double-report).
    std::vector<int> secondDeltas;
    activeBar->setTopInsetListener([&secondDeltas](int d) { secondDeltas.push_back(d); });
    ASSERT_EQ(firstDeltas.size(), 2u);
    EXPECT_EQ(firstDeltas[1], -firstDeltas[0]);
    ASSERT_EQ(secondDeltas.size(), 1u);
    EXPECT_EQ(secondDeltas[0], firstDeltas[0]);

    activeSource.st = StyleBarState{};
    activeBar->refresh();
    pump(30);
    ASSERT_EQ(secondDeltas.size(), 2u);
    EXPECT_EQ(secondDeltas[1], -secondDeltas[0]);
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
