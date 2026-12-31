/*
 * Xournal++
 *
 * GTK4 tests of the flow box which has widgets only for the items in sight
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "gui/widgets/FlowLayout.h"
#include "gui/widgets/LazyFlowBox.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;
using xoj::widgets::FlowLayout;
using xoj::widgets::LazyFlowBox;

constexpr FlowLayout::Spec SPEC{7, 6, 8};

/// The places are those which GtkFlowBox gives, for items of all sizes and lists of all widths
TEST(FlowLayoutGtkTest, itemsLieWhereAGtkFlowBoxPutsThem) {
    if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
        GTEST_SKIP() << "Requires a GTK display";
    }
    std::mt19937 random(7);  // NOLINT(cert-msc51-cpp): the same lists in every run
    for (int round = 0; round < 60; ++round) {
        const size_t count = 1 + random() % 40;
        const bool alike = round % 3 == 0;
        std::vector<FlowLayout::Size> sizes;
        for (size_t i = 0; i < count; ++i) {
            sizes.push_back(alike ? FlowLayout::Size{110, 150} :
                                    FlowLayout::Size{20 + static_cast<int>(random() % 120),
                                                     30 + static_cast<int>(random() % 160)});
        }
        const int width = std::max(FlowLayout::minimumWidth(sizes), 100 + static_cast<int>(random() % 900));

        GtkWidget* box = gtk_flow_box_new();
        g_object_ref_sink(box);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(box), SPEC.columnSpacing);
        gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(box), SPEC.rowSpacing);
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(box), std::min<guint>(SPEC.maxColumns, count));
        gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(box, GTK_ALIGN_START);
        gtk_widget_set_size_request(box, width, -1);
        std::vector<GtkWidget*> children;
        for (const auto& size: sizes) {
            GtkWidget* content = gtk_drawing_area_new();
            gtk_widget_set_size_request(content, size.width, size.height);
            gtk_flow_box_append(GTK_FLOW_BOX(box), content);
            children.push_back(gtk_widget_get_parent(content));
        }
        // What the style adds to each item
        int padding = 0;
        gtk_widget_measure(children[0], GTK_ORIENTATION_HORIZONTAL, -1, &padding, nullptr, nullptr, nullptr);
        padding -= sizes[0].width;
        for (auto& size: sizes) {
            size.width += padding;
            size.height += padding;
        }
        const FlowLayout layout(sizes, SPEC, width);
        int height = 0;
        gtk_widget_measure(box, GTK_ORIENTATION_HORIZONTAL, -1, nullptr, nullptr, nullptr, nullptr);
        gtk_widget_measure(box, GTK_ORIENTATION_VERTICAL, width, &height, nullptr, nullptr, nullptr);
        EXPECT_EQ(layout.getHeight(), height);
        const GtkAllocation all{0, 0, width, height};
        gtk_widget_size_allocate(box, &all, -1);
        for (size_t i = 0; i < count; ++i) {
            const auto real = boundsIn(children[i], box);
            const GdkRectangle place = layout.getPlace(i);
            const bool same = std::abs(real.origin.x - static_cast<float>(place.x)) < 0.01F &&
                              std::abs(real.origin.y - static_cast<float>(place.y)) < 0.01F &&
                              std::abs(real.size.width - static_cast<float>(place.width)) < 0.01F &&
                              std::abs(real.size.height - static_cast<float>(place.height)) < 0.01F;
            ASSERT_TRUE(same) << "round " << round << ", item " << i << " of " << count << ", width " << width << ": "
                              << real.origin.x << "," << real.origin.y << " " << real.size.width << "x"
                              << real.size.height << " in GTK, " << place.x << "," << place.y << " " << place.width
                              << "x" << place.height;
        }
        g_object_unref(box);
    }
}

TEST(FlowLayoutTest, theItemsBetweenTwoHeightsAreWholeRows) {
    // Rows from 0 to 10, from 18 to 28, from 36 to 46. The last one is not full
    const FlowLayout layout(std::vector<FlowLayout::Size>(8, {10, 10}), {3, 6, 8}, 50);
    ASSERT_EQ(layout.getColumns(), 3U);
    using Range = std::pair<size_t, size_t>;
    EXPECT_EQ(layout.getItemsBetween(0, 5), Range(0, 3));
    EXPECT_EQ(layout.getItemsBetween(-100, 1000), Range(0, 8));
    EXPECT_EQ(layout.getItemsBetween(12, 30), Range(3, 6));
    EXPECT_EQ(layout.getItemsBetween(40, 41), Range(6, 8));
    EXPECT_EQ(layout.getItemsBetween(100, 200), Range(8, 8));
    EXPECT_EQ(FlowLayout({}, SPEC, 100).getHeight(), 0);
    EXPECT_EQ(FlowLayout({}, SPEC, 100).getItemsBetween(0, 100), Range(0, 0));
}

/// A list of labels in a window
class LazyFlowBoxGtkTest: public ::testing::Test, private LazyFlowBox::Client {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        window = gtk_window_new();
        gtk_window_set_default_size(GTK_WINDOW(window), 260, 500);
        scroller = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        // Two columns, also if the window is made as large as the screen
        GtkWidget* clamp = adw_clamp_new();
        adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 260);
        adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 260);
        adw_clamp_set_child(ADW_CLAMP(clamp), scroller);
        gtk_window_set_child(GTK_WINDOW(window), clamp);
        list = std::make_unique<LazyFlowBox>(static_cast<LazyFlowBox::Client&>(*this), SPEC);
        gtk_widget_set_valign(list->getWidget(), GTK_ALIGN_START);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list->getWidget());
        list->followScroller(GTK_SCROLLED_WINDOW(scroller));
    }
    void TearDown() override {
        if (window) {
            list.reset();
            EXPECT_EQ(made, 0);
            gtk_window_destroy(GTK_WINDOW(window));
            runMainLoop(30);
        }
    }
    void show(size_t count) {
        list->reset(count);
        gtk_window_present(GTK_WINDOW(window));
        ASSERT_TRUE(waitFor([this] { return gtk_widget_get_height(scroller) > 0; }));
        runMainLoop();
    }
    GtkAdjustment* position() const { return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller)); }

    bool measureItemFrame() override { return false; }
    FlowLayout::Size getItemSize(size_t) const override { return {100, height}; }
    GtkWidget* makeItem(size_t index) override {
        ++made;
        GtkWidget* content = gtk_label_new(std::to_string(index).c_str());
        gtk_widget_set_size_request(content, 90, height - 10);
        return LazyFlowBox::newItem(content);
    }
    void dropItem(size_t) override { --made; }
    void listLaidOut() override { ++laidOut; }
    std::optional<size_t> getItemToEnter() const override { return itemToEnter; }

    GtkWidget* window = nullptr;
    GtkWidget* scroller = nullptr;
    std::unique_ptr<LazyFlowBox> list;
    int height = 120;
    int made = 0;
    int laidOut = 0;
    std::optional<size_t> itemToEnter;
};

TEST_F(LazyFlowBoxGtkTest, theNumberOfWidgetsDoesNotGrowWithTheList) {
    show(50);
    const int few = made;
    EXPECT_GE(few, 8);
    show(20000);
    EXPECT_EQ(made, few);
    EXPECT_EQ(laidOut, 1);
    // Two columns, 128 from row to row: the scrollbar is right without the widgets
    EXPECT_EQ(gtk_adjustment_get_upper(position()), 10000 * 128 - 8);
    for (const double part: {0.3, 1.0, 0.7, 0.0}) {
        gtk_adjustment_set_value(position(), part * gtk_adjustment_get_upper(position()));
        runMainLoop(50);
        EXPECT_GE(made, 8);
        EXPECT_LE(made, 2 * few);
    }
}

TEST_F(LazyFlowBoxGtkTest, thePlaceOfANewItemIsKnownBeforeItIsLaidOut) {
    show(100);
    for (size_t i = 100; i < 200; ++i) {
        list->insert(i);
    }
    const auto place = list->getPlace(199);
    ASSERT_TRUE(place);
    EXPECT_EQ(place->y, 99 * 128);
    gtk_adjustment_clamp_page(position(), place->y, place->y + place->height);
    runMainLoop(50);
    EXPECT_EQ(gtk_adjustment_get_value(position()) + gtk_adjustment_get_page_size(position()), 99 * 128 + 120);
}

TEST_F(LazyFlowBoxGtkTest, theKeysOfAFlowBoxMoveTheFocus) {
    show(1001);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_TAB_FORWARD);
    const auto focused = [this]() -> std::optional<size_t> {
        return list->indexOf(gtk_root_get_focus(GTK_ROOT(window)));
    };
    ASSERT_EQ(focused(), 0U);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_DOWN);
    EXPECT_EQ(focused(), 2U);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_RIGHT);
    EXPECT_EQ(focused(), 3U);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_UP);
    EXPECT_EQ(focused(), 1U);
}

TEST_F(LazyFlowBoxGtkTest, theKeyboardComesToTheItemOfTheOwner) {
    show(1000);
    itemToEnter = 700;
    for (const GtkDirectionType direction: {GTK_DIR_TAB_FORWARD, GTK_DIR_TAB_BACKWARD}) {
        gtk_root_set_focus(GTK_ROOT(window), nullptr);
        gtk_widget_child_focus(list->getWidget(), direction);
        EXPECT_EQ(list->indexOf(gtk_root_get_focus(GTK_ROOT(window))), 700U);
    }
}

}  // namespace
