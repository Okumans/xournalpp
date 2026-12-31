/*
 * Xournal++
 *
 * GTK4 tests of the flow box which has widgets only for the items in sight
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <functional>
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

    bool measureItemFrame() override {
        ++frameMeasurements;
        return false;
    }
    FlowLayout::Size getItemSize(size_t) const override { return {100, height}; }
    GtkWidget* makeItem(size_t index) override {
        ++made;
        GtkWidget* content = gtk_label_new(std::to_string(index).c_str());
        gtk_widget_set_size_request(content, 90, height - 10);
        return LazyFlowBox::newItem(content);
    }
    void dropItem(size_t) override { --made; }
    void listLaidOut() override {
        ++laidOut;
        if (onLaidOut) {
            onLaidOut();
        }
    }
    std::optional<size_t> getItemToEnter() const override { return itemToEnter; }

    GtkWidget* window = nullptr;
    GtkWidget* scroller = nullptr;
    std::unique_ptr<LazyFlowBox> list;
    int height = 120;
    int made = 0;
    int laidOut = 0;
    int frameMeasurements = 0;
    std::function<void()> onLaidOut;
    std::optional<size_t> itemToEnter;
};

TEST_F(LazyFlowBoxGtkTest, theNumberOfWidgetsDoesNotGrowWithTheList) {
    show(50);
    const int few = made;
    EXPECT_GE(few, 8);
    show(20000);
    EXPECT_EQ(made, few);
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

namespace {
/// Runs the shortcut of the widget's class for a key
bool pressShortcut(GtkWidget* widget, guint key) {
    GListModel* controllers = gtk_widget_observe_controllers(widget);
    bool done = false;
    for (guint i = 0; !done && i < g_list_model_get_n_items(controllers); ++i) {
        auto* c = GTK_EVENT_CONTROLLER(g_list_model_get_item(controllers, i));
        if (GTK_IS_SHORTCUT_CONTROLLER(c)) {
            for (guint n = 0; !done && n < g_list_model_get_n_items(G_LIST_MODEL(c)); ++n) {
                auto* s = GTK_SHORTCUT(g_list_model_get_item(G_LIST_MODEL(c), n));
                GtkShortcutTrigger* t = gtk_shortcut_get_trigger(s);
                if (GTK_IS_KEYVAL_TRIGGER(t) && gtk_keyval_trigger_get_keyval(GTK_KEYVAL_TRIGGER(t)) == key &&
                    gtk_keyval_trigger_get_modifiers(GTK_KEYVAL_TRIGGER(t)) == 0) {
                    gtk_shortcut_action_activate(gtk_shortcut_get_action(s), GTK_SHORTCUT_ACTION_EXCLUSIVE, widget,
                                                 gtk_shortcut_get_arguments(s));
                    done = true;
                }
                g_object_unref(s);
            }
        }
        g_object_unref(c);
    }
    g_object_unref(controllers);
    return done;
}
}  // namespace

/// Keys do what they do in a GtkFlowBox with the same items, also from right to left
TEST_F(LazyFlowBoxGtkTest, theKeysAreThoseOfAGtkFlowBox) {
    for (const GtkTextDirection text: {GTK_TEXT_DIR_LTR, GTK_TEXT_DIR_RTL}) {
        SCOPED_TRACE(text == GTK_TEXT_DIR_RTL ? "right to left" : "left to right");
        gtk_widget_set_direction(list->getWidget(), text);
        show(31);
        GtkWidget* other = gtk_window_new();
        gtk_window_set_default_size(GTK_WINDOW(other), 260, 500);
        GtkWidget* otherScroller = gtk_scrolled_window_new();
        GtkWidget* box = gtk_flow_box_new();
        gtk_widget_set_direction(box, text);
        gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(box), GTK_SELECTION_NONE);
        gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(box), 2);
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(box), 2);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(box), 6);
        gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(box), 8);
        for (int i = 0; i < 31; ++i) {
            GtkWidget* content = gtk_label_new(std::to_string(i).c_str());
            gtk_widget_set_size_request(content, 90, height - 10);
            gtk_flow_box_append(GTK_FLOW_BOX(box), content);
        }
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(otherScroller), box);
        gtk_window_set_child(GTK_WINDOW(other), otherScroller);
        gtk_window_present(GTK_WINDOW(other));
        ASSERT_TRUE(waitFor([&] { return gtk_widget_get_height(box) > 0; }));
        runMainLoop(100);

        const auto mine = [&]() -> int {
            const auto i = list->indexOf(gtk_root_get_focus(GTK_ROOT(window)));
            return i ? static_cast<int>(*i) : -1;
        };
        const auto real = [&]() -> int {
            GtkWidget* w = gtk_root_get_focus(GTK_ROOT(other));
            return w && GTK_IS_FLOW_BOX_CHILD(w) ? gtk_flow_box_child_get_index(GTK_FLOW_BOX_CHILD(w)) : -1;
        };
        gtk_root_set_focus(GTK_ROOT(window), nullptr);
        gtk_root_set_focus(GTK_ROOT(other), nullptr);
        gtk_widget_child_focus(list->getWidget(), GTK_DIR_TAB_FORWARD);
        gtk_widget_child_focus(box, GTK_DIR_TAB_FORWARD);
        EXPECT_EQ(mine(), real()) << "Tab into the list";
        std::mt19937 random(3);  // NOLINT(cert-msc51-cpp)
        const std::vector<guint> keys{GDK_KEY_Down,  GDK_KEY_Down, GDK_KEY_Up,  GDK_KEY_Left,
                                      GDK_KEY_Right, GDK_KEY_Home, GDK_KEY_End, GDK_KEY_Right};
        for (int i = 0; i < 80; ++i) {
            const int before = real();
            const guint key = keys[random() % keys.size()];
            ASSERT_TRUE(pressShortcut(list->getWidget(), key));
            ASSERT_TRUE(pressShortcut(box, key));
            ASSERT_EQ(mine(), real()) << gdk_keyval_name(key) << " from " << before;
        }
        gtk_window_destroy(GTK_WINDOW(other));
        runMainLoop(30);
    }
}

/// Page Down shows the next rows, and Page Up goes back
TEST_F(LazyFlowBoxGtkTest, thePageKeysGoThroughTheWholeList) {
    show(101);
    // Whatever GTK asks for meanwhile
    const auto measure = [this] {
        int least = 0;
        gtk_widget_measure(list->getWidget(), GTK_ORIENTATION_VERTICAL, 900, &least, nullptr, nullptr, nullptr);
    };
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_TAB_FORWARD);
    const auto focused = [&] { return list->indexOf(gtk_root_get_focus(GTK_ROOT(window))).value_or(9999); };
    size_t before = focused();
    ASSERT_EQ(before, 0U);
    int steps = 0;
    while (steps < 100) {
        measure();
        pressShortcut(list->getWidget(), GDK_KEY_Page_Down);
        runMainLoop(20);
        if (focused() == before) {
            break;
        }
        EXPECT_GT(focused(), before);
        EXPECT_LE(focused(), before + 8);
        before = focused();
        ++steps;
    }
    EXPECT_GE(focused(), 99U);
    steps = 0;
    while (steps < 100) {
        measure();
        pressShortcut(list->getWidget(), GDK_KEY_Page_Up);
        runMainLoop(20);
        if (focused() == before) {
            break;
        }
        EXPECT_LT(focused(), before);
        before = focused();
        ++steps;
    }
    EXPECT_LE(focused(), 1U);
}

/// From right to left the first item of a row is on the right
TEST_F(LazyFlowBoxGtkTest, fromRightToLeftTheColumnsAreMirrored) {
    gtk_widget_set_direction(list->getWidget(), GTK_TEXT_DIR_RTL);
    show(20);
    GtkWidget* first = gtk_widget_get_first_child(list->getWidget());
    GtkWidget* second = gtk_widget_get_next_sibling(first);
    EXPECT_GT(boundsIn(first, scroller).origin.x, boundsIn(second, scroller).origin.x);
    const auto place = list->getPlace(0);
    ASSERT_TRUE(place);
    EXPECT_EQ(static_cast<float>(place->x), boundsIn(first, list->getWidget()).origin.x);
}

/// GTK may ask for the height at another width at any time, without laying the list out again
TEST_F(LazyFlowBoxGtkTest, aMeasurementDoesNotChangeTheListOnScreen) {
    show(1000);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_TAB_FORWARD);
    int least = 0;
    gtk_widget_measure(list->getWidget(), GTK_ORIENTATION_VERTICAL, 900, &least, nullptr, nullptr, nullptr);
    gtk_widget_child_focus(list->getWidget(), GTK_DIR_DOWN);
    EXPECT_EQ(list->indexOf(gtk_root_get_focus(GTK_ROOT(window))).value_or(9999), 2U) << "the row below";
    gtk_widget_measure(list->getWidget(), GTK_ORIENTATION_VERTICAL, 901, &least, nullptr, nullptr, nullptr);
    gtk_adjustment_set_value(position(), 3000);
    runMainLoop(100);
    bool shown = false;
    for (GtkWidget* c = gtk_widget_get_first_child(list->getWidget()); c; c = gtk_widget_get_next_sibling(c)) {
        const auto b = boundsIn(c, scroller);
        shown = shown || (b.origin.y < 250 && b.origin.y + b.size.height > 100);
    }
    EXPECT_TRUE(shown) << "nothing in the middle of the visible part";
}

/// A list which is centred and only as wide as its items, as in the sidebar, gets more columns with more items
TEST_F(LazyFlowBoxGtkTest, itIsToldWhenThePlacesHoldAfterAChange) {
    gtk_widget_set_halign(list->getWidget(), GTK_ALIGN_CENTER);
    show(1);
    EXPECT_TRUE(list->isLaidOut());
    const std::vector<std::function<void()>> changes{[&] { list->reset(100); }, [&] { list->insert(7); },
                                                     [&] { list->remove(3); }, [&] { list->move(2, 60); },
                                                     [&] { list->resize(); }};
    for (size_t i = 0; i < changes.size(); ++i) {
        SCOPED_TRACE(i);
        std::optional<GdkRectangle> announced;
        onLaidOut = [&] { announced = list->getPlace(50); };
        const int before = laidOut;
        changes[i]();
        EXPECT_FALSE(list->isLaidOut());
        ASSERT_TRUE(waitFor([&] { return laidOut > before; }));
        EXPECT_TRUE(list->isLaidOut());
        ASSERT_TRUE(announced);
        runMainLoop(50);
        const auto now = list->getPlace(50);
        EXPECT_EQ(announced->y, now->y);
        EXPECT_EQ(now->y, 25 * 128) << "two columns";
    }
    onLaidOut = nullptr;
}

/// A drag asks for all places with each move of the pointer
TEST_F(LazyFlowBoxGtkTest, allPlacesTakeOneMeasurement) {
    show(1000);
    frameMeasurements = 0;
    const auto places = list->getPlaces();
    EXPECT_EQ(frameMeasurements, 1);
    ASSERT_EQ(places.size(), 1000U);
    for (const size_t i: {0U, 1U, 500U, 999U}) {
        const auto place = list->getPlace(i);
        ASSERT_TRUE(place);
        EXPECT_TRUE(gdk_rectangle_equal(&places[i], &*place)) << i;
    }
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

/// A list in the middle has no width at all without items. A document is without pages while another one replaces it
TEST_F(LazyFlowBoxGtkTest, aListWhichLostItsItemsMakesNone) {
    gtk_widget_set_halign(list->getWidget(), GTK_ALIGN_CENTER);
    show(4);
    ASSERT_EQ(made, 4);
    list->reset(0);
    runMainLoop(50);
    EXPECT_EQ(gtk_widget_get_width(list->getWidget()), 0);
    EXPECT_EQ(made, 0);
    int measured = -1;
    gtk_widget_measure(list->getWidget(), GTK_ORIENTATION_VERTICAL, 0, &measured, nullptr, nullptr, nullptr);
    EXPECT_EQ(measured, 0);
    list->reset(2);
    runMainLoop(50);
    EXPECT_EQ(made, 2);
}

/// It is not laid out again and again while nothing changes
TEST_F(LazyFlowBoxGtkTest, theListComesToRest) {
    show(1000);
    gtk_adjustment_set_value(position(), 9000);
    int frames = 0;
    const gulong id = g_signal_connect_swapped(gtk_widget_get_frame_clock(window), "layout",
                                               G_CALLBACK(+[](int* n) { ++*n; }), &frames);
    EXPECT_TRUE(waitFor([&] {
        const int before = frames;
        runMainLoop(200);
        return frames == before;
    }));
    g_signal_handler_disconnect(gtk_widget_get_frame_clock(window), id);
}

}  // namespace
