/*
 * Xournal++
 *
 * GTK tests of the shape style row (ShapeStyleBar) against a fake ShapeStyleSource
 *
 * @license GNU GPLv2 or later
 */

#include <functional>  // for function
#include <memory>      // for unique_ptr, make_unique
#include <string>      // for string
#include <utility>     // for move
#include <vector>      // for vector

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/shapestyle/ShapeStyleModel.h"
#include "control/shapestyle/ShapeStyleSource.h"
#include "gui/shapestyle/ShapeStyleBar.h"
#include "gui/toolbarMenubar/SizeDot.h"
#include "gui/toolbarMenubar/model/ColorPalette.h"
#include "model/LineStyle.h"
#include "model/ShapeTypes.h"
#include "util/Color.h"

#include "filesystem.h"

using namespace xoj::shapestyle;

namespace {

class FakeSource: public ShapeStyleSource {
public:
    State st;
    int applyCount = 0;
    std::function<void()> listener;

    State state() const override { return st; }
    void apply(const ShapeStyleEdit&) override { ++applyCount; }
    void setStateListener(std::function<void()> cb) override { listener = std::move(cb); }
};

ShapeStyleSource::State rectangles(size_t key = 1) {
    ShapeStyleSource::State st;
    st.mode = RowMode::Selection;
    st.targetKey = key;
    st.widthPresets = {0.42, 0.85, 1.41, 2.26, 5.67};
    ShapeStyleSummary& s = st.summary;
    s.count = 2;
    s.allClosed = true;
    s.allCornered = true;
    s.color = Color(0xff0000ffU);
    s.fill = std::optional<Color>{};
    s.width = 1.41;
    s.lineStyle = LineStyle{};
    s.corners = ShapeCorners::Round;
    s.opacity = 1.0;
    return st;
}

ShapeStyleSource::State arrows(size_t key = 2) {
    ShapeStyleSource::State st = rectangles(key);
    ShapeStyleSummary& s = st.summary;
    s.allClosed = false;
    s.allCornered = false;
    s.allLinear = true;
    s.fill.reset();
    s.corners.reset();
    s.startHead = ArrowHead::None;
    s.endHead = ArrowHead::Arrow;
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

class ShapeStyleBarTest: public ::testing::Test {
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
        // The clamp lets a test give the row a narrow width in the real layout (the window is as wide as the screen)
        clamp = ADW_CLAMP(adw_clamp_new());
        adw_clamp_set_maximum_size(clamp, 10000);
        adw_clamp_set_tightening_threshold(clamp, 10000);
        adw_clamp_set_child(clamp, GTK_WIDGET(slot));
        gtk_revealer_set_child(revealer, GTK_WIDGET(clamp));
        gtk_box_append(GTK_BOX(box), GTK_WIDGET(revealer));
        gtk_box_append(GTK_BOX(box), gtk_label_new("canvas"));
        gtk_window_set_child(GTK_WINDOW(window), box);
        gtk_window_set_default_size(GTK_WINDOW(window), 1200, 200);

        bar = std::make_unique<ShapeStyleBar>(revealer, slot, &source, [this]() -> const Palette& { return *palette; });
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

    void setState(const ShapeStyleSource::State& st) {
        source.st = st;
        bar->refresh();
        pump(30);
    }

    bool groupVisible(const char* group) {
        GtkWidget* w = findByName(GTK_WIDGET(slot), std::string("shapeStyleGroup-") + group);
        EXPECT_NE(w, nullptr) << group;
        return w && gtk_widget_get_visible(w);
    }

    FakeSource source;
    std::unique_ptr<Palette> palette;
    GtkWidget* window = nullptr;
    GtkRevealer* revealer = nullptr;
    GtkBox* slot = nullptr;
    AdwClamp* clamp = nullptr;
    std::unique_ptr<ShapeStyleBar> bar;
};

}  // namespace

TEST_F(ShapeStyleBarTest, HiddenWithoutShapes) {
    setState(rectangles());
    EXPECT_TRUE(gtk_revealer_get_reveal_child(revealer));
    ShapeStyleSource::State hidden;
    setState(hidden);
    EXPECT_FALSE(gtk_revealer_get_reveal_child(revealer));
    EXPECT_NE(findByName(GTK_WIDGET(slot), "shapeStyleRow"), nullptr);
}

TEST_F(ShapeStyleBarTest, WidthIsFiveStrokeCircles) {
    auto st = rectangles();
    st.summary.width = st.widthPresets[TOOL_SIZE_THICK];
    setState(st);
    std::vector<GtkToggleButton*> toggles;
    collectToggles(bar->groupWidget(StyleGroup::Width), toggles);
    ASSERT_EQ(toggles.size(), 5u);
    for (size_t i = 0; i < toggles.size(); ++i) {
        // Each toggle shows the dot of its size (the painter the header popover uses), in the header's order
        GtkWidget* dot = gtk_button_get_child(GTK_BUTTON(toggles[i]));
        ASSERT_NE(dot, nullptr) << i;
        EXPECT_EQ(xoj::toolbar::getSizeDot(dot), static_cast<ToolSize>(i)) << i;
        EXPECT_EQ(gtk_toggle_button_get_active(toggles[i]), i == TOOL_SIZE_THICK) << i;
        EXPECT_NE(gtk_widget_get_tooltip_text(GTK_WIDGET(toggles[i])), nullptr) << i;
    }
    // A width that is none of the sizes lights none of them
    st.summary.width = 3.0;
    setState(st);
    for (auto* t: toggles) {
        EXPECT_FALSE(gtk_toggle_button_get_active(t));
    }
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, GroupsFollowContext) {
    setState(rectangles());
    EXPECT_TRUE(groupVisible("stroke"));
    EXPECT_TRUE(groupVisible("fill"));
    EXPECT_TRUE(groupVisible("corners"));
    EXPECT_FALSE(groupVisible("heads"));
    EXPECT_TRUE(groupVisible("order"));
    EXPECT_EQ(bar->groupWidget(StyleGroup::Corners), findByName(GTK_WIDGET(slot), "shapeStyleGroup-corners"));

    setState(arrows());
    EXPECT_FALSE(groupVisible("fill"));
    EXPECT_FALSE(groupVisible("corners"));
    EXPECT_TRUE(groupVisible("heads"));
    EXPECT_TRUE(groupVisible("width"));
    EXPECT_TRUE(groupVisible("lineStyle"));
    EXPECT_TRUE(groupVisible("opacity"));
}

TEST_F(ShapeStyleBarTest, SyncDoesNotEmitEdits) {
    setState(rectangles());
    auto st = rectangles();
    st.summary.width = 0.42;
    st.summary.opacity = 0.5;
    st.summary.corners = ShapeCorners::Sharp;
    st.summary.fill = std::optional<Color>{Color(0x80ff0000U)};
    st.summary.color = Color(0xff00ff00U);
    setState(st);
    // Mixed values
    st.summary.width.reset();
    st.summary.corners.reset();
    st.summary.opacity.reset();
    st.summary.fill.reset();
    st.summary.color.reset();
    setState(st);
    setState(arrows());
    auto tool = rectangles(0);
    tool.mode = RowMode::Tool;
    setState(tool);
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, PopoverClosesOnTargetChange) {
    setState(rectangles(7));
    GtkWidget* group = bar->groupWidget(StyleGroup::Opacity);
    ASSERT_NE(group, nullptr);
    auto* button = GTK_MENU_BUTTON(findFirst(group, GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    gtk_menu_button_popup(button);
    pump(100);
    GtkPopover* popover = gtk_menu_button_get_popover(button);
    ASSERT_NE(popover, nullptr);
    ASSERT_TRUE(gtk_widget_get_visible(GTK_WIDGET(popover)));

    // The same elements again (e.g. after an edit rebuilt the selection): the popover stays open
    setState(rectangles(7));
    EXPECT_TRUE(gtk_widget_get_visible(GTK_WIDGET(popover)));

    // Other elements: it closes, and nothing is applied to them
    setState(rectangles(8));
    pump(50);
    EXPECT_FALSE(gtk_widget_get_visible(GTK_WIDGET(popover)));
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, ListenerUnsubscribesOnDestruction) {
    EXPECT_TRUE(static_cast<bool>(source.listener));
    bar.reset();
    EXPECT_FALSE(static_cast<bool>(source.listener));
}

TEST_F(ShapeStyleBarTest, StrokePopoverMarksCurrentColour) {
    auto st = rectangles();
    st.summary.color = palette->getColorAt(1).getColor();
    setState(st);
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Stroke), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    gtk_menu_button_popup(button);
    pump(100);
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(button));
    int swatches = 0;
    int selected = 0;
    std::function<void(GtkWidget*)> walk = [&](GtkWidget* w) {
        if (gtk_widget_has_css_class(w, "shape-style-swatch")) {
            ++swatches;
            selected += gtk_widget_has_css_class(w, "selected") ? 1 : 0;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
            walk(c);
        }
    };
    walk(popover);
    EXPECT_EQ(swatches, static_cast<int>(palette->size()));
    EXPECT_EQ(selected, 1);
    gtk_popover_popdown(GTK_POPOVER(popover));
    pump(50);
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, FillPopoverLeadsWithNoneSwatch) {
    // No fill is the first swatch of the first row; the palette colours sit in the columns after it on every row
    setState(rectangles());  // no fill
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Fill), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    gtk_menu_button_popup(button);
    pump(100);
    GtkWidget* popover = GTK_WIDGET(gtk_menu_button_get_popover(button));
    auto* grid = GTK_GRID(findFirst(popover, GTK_TYPE_GRID));
    ASSERT_NE(grid, nullptr);
    GtkWidget* none = gtk_grid_get_child_at(grid, 0, 0);
    ASSERT_NE(none, nullptr);
    EXPECT_STREQ(gtk_widget_get_name(none), "shapeStyleNoFill");
    EXPECT_TRUE(gtk_widget_has_css_class(none, "selected"));
    ASSERT_GE(palette->size(), 6U);
    EXPECT_NE(gtk_grid_get_child_at(grid, 1, 0), nullptr);  // the first colour
    EXPECT_NE(gtk_grid_get_child_at(grid, 5, 0), nullptr);  // the fifth
    EXPECT_EQ(gtk_grid_get_child_at(grid, 0, 1), nullptr);  // later rows leave the None column empty
    EXPECT_NE(gtk_grid_get_child_at(grid, 1, 1), nullptr);  // the sixth colour, under the first

    // A fill colour moves the mark off None
    auto st = rectangles();
    st.summary.fill = std::optional<Color>(palette->getColorAt(0).getColor());
    setState(st);
    pump(50);
    EXPECT_FALSE(gtk_widget_has_css_class(none, "selected"));

    g_signal_emit_by_name(none, "clicked");
    pump(50);
    EXPECT_EQ(source.applyCount, 1);
}

namespace {
/// Shown in the row: visible for the context and not moved into the overflow menu
bool inRow(GtkWidget* w) { return w && gtk_widget_get_visible(w) && gtk_widget_get_child_visible(w); }

/// Lays the row out at `width` px, as the window would
void allocateRow(GtkWidget* row, int width) {
    int height = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_VERTICAL, -1, nullptr, &height, nullptr, nullptr);
    gtk_widget_allocate(row, width, height, -1, nullptr);
}
}  // namespace

TEST_F(ShapeStyleBarTest, OverflowMovesLowestPriorityGroups) {
    setState(rectangles());
    GtkWidget* row = findByName(GTK_WIDGET(slot), "shapeStyleRow");
    ASSERT_NE(row, nullptr);
    GtkWidget* more = bar->moreButton();
    ASSERT_NE(more, nullptr);

    // The row never asks for more than the "⋯" button: it cannot force the window wider
    int minWidth = 0;
    int natWidth = 0;
    gtk_widget_measure(row, GTK_ORIENTATION_HORIZONTAL, -1, &minWidth, &natWidth, nullptr, nullptr);
    EXPECT_LT(minWidth, 120);
    EXPECT_LE(natWidth, 900);

    allocateRow(row, 900);
    EXPECT_FALSE(inRow(more));
    for (StyleGroup g: {StyleGroup::Stroke, StyleGroup::Fill, StyleGroup::Width, StyleGroup::LineStyle,
                        StyleGroup::Corners, StyleGroup::Opacity, StyleGroup::Order}) {
        EXPECT_TRUE(inRow(bar->groupWidget(g))) << static_cast<int>(g);
        EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(g))) << static_cast<int>(g);
    }

    allocateRow(row, 320);
    EXPECT_TRUE(inRow(more));
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::Stroke)));
    EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Stroke)));
    for (StyleGroup g: {StyleGroup::Opacity, StyleGroup::Order}) {
        EXPECT_FALSE(inRow(bar->groupWidget(g))) << static_cast<int>(g);
        EXPECT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(g))) << static_cast<int>(g);
    }
    // Groups that do not apply to rectangles are in neither place
    EXPECT_FALSE(inRow(bar->groupWidget(StyleGroup::Heads)));
    EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Heads)));

    allocateRow(row, 900);
    EXPECT_FALSE(inRow(more));
    EXPECT_TRUE(inRow(bar->groupWidget(StyleGroup::Order)));
    EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Order)));
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, TopInsetFollowsRowVisibility) {
    std::vector<int> deltas;
    bar->setTopInsetListener([&deltas](int d) { deltas.push_back(d); });
    setState(rectangles(1));
    ASSERT_EQ(deltas.size(), 1u);
    EXPECT_GT(deltas[0], 20);
    EXPECT_LT(deltas[0], 80);
    setState(rectangles(2));  // still shown
    setState(arrows());
    EXPECT_EQ(deltas.size(), 1u);
    setState(ShapeStyleSource::State{});
    ASSERT_EQ(deltas.size(), 2u);
    EXPECT_EQ(deltas[1], -deltas[0]);
    bar->setAllowed(false);
    setState(rectangles());
    EXPECT_EQ(deltas.size(), 2u);  // not shown without the header bar
}

TEST_F(ShapeStyleBarTest, SwatchPopoverDoesNotGrowHandlers) {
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

TEST_F(ShapeStyleBarTest, SyncShowsExactSliderValue) {
    auto st = rectangles();
    st.summary.opacity = 0.37;
    setState(st);
    auto* button = GTK_MENU_BUTTON(findFirst(bar->groupWidget(StyleGroup::Opacity), GTK_TYPE_MENU_BUTTON));
    ASSERT_NE(button, nullptr);
    GtkWidget* range = findFirst(GTK_WIDGET(gtk_menu_button_get_popover(button)), GTK_TYPE_RANGE);
    ASSERT_NE(range, nullptr);
    // The knob shows the shapes' value: it is not snapped to the slider's steps, and nothing is applied
    EXPECT_DOUBLE_EQ(gtk_range_get_value(GTK_RANGE(range)), 37.0);
    EXPECT_EQ(source.applyCount, 0);
}

TEST_F(ShapeStyleBarTest, DestroyWithOpenOverflowMenu) {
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

TEST_F(ShapeStyleBarTest, MenuEntryReturnsWhenAGroupComesBackBeforeTheNextLayout) {
    adw_clamp_set_maximum_size(clamp, 320);
    adw_clamp_set_tightening_threshold(clamp, 320);
    setState(rectangles());
    pump(100);
    ASSERT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Order)));

    // Order does not apply to the Shape tool: hidden, then back, with no layout in between
    auto tool = rectangles();
    tool.mode = RowMode::Tool;
    source.st = tool;
    bar->refresh();
    EXPECT_FALSE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Order)));
    source.st = rectangles(5);
    bar->refresh();
    pump(100);
    EXPECT_FALSE(inRow(bar->groupWidget(StyleGroup::Order)));
    EXPECT_TRUE(gtk_widget_get_visible(bar->menuGroupWidget(StyleGroup::Order)));
}
