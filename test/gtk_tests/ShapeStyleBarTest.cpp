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

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/shapestyle/ShapeStyleModel.h"
#include "control/shapestyle/ShapeStyleSource.h"
#include "gui/shapestyle/ShapeStyleBar.h"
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
        gtk_revealer_set_child(revealer, GTK_WIDGET(slot));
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
