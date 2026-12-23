/*
 * Xournal++
 *
 * GTK4 integration tests for the geometry of the sidebar: what it shows lies in its middle.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <cmath>
#include <string>

#include <glib-object.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/MainWindow.h"

#include "SidebarGtkFixture.h"

namespace {

using namespace xoj::sidebar_test;

class SidebarLayoutGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        g_object_get(gtk_settings_get_default(), "gtk-overlay-scrolling", &this->overlayScrolling, nullptr);
    }
    void TearDown() override {
        useOverlayScrolling(this->overlayScrolling);
        SidebarGtkFixture::TearDown();
    }

    static void useOverlayScrolling(bool overlay) {
        g_object_set(gtk_settings_get_default(), "gtk-overlay-scrolling", static_cast<gboolean>(overlay), nullptr);
        runMainLoop();
    }

    struct Free {
        float left;
        float right;
    };
    /// The space left and right of the widgets first..last: in the sidebar, or next to a scrollbar that takes its place
    Free freeSpace(GtkWidget* first, GtkWidget* last) const {
        GtkWidget* area = shown("sidebar");
        float width = static_cast<float>(gtk_widget_get_width(area));
        gboolean overlay = true;
        g_object_get(gtk_settings_get_default(), "gtk-overlay-scrolling", &overlay, nullptr);
        if (!overlay) {
            area = scrollerOf(first);
            width = static_cast<float>(gtk_widget_get_width(area));
            GtkWidget* bar = gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(area));
            if (gtk_widget_get_child_visible(bar)) {
                width = boundsIn(bar, area).origin.x;
            }
        }
        const auto a = boundsIn(first, area);
        const auto b = boundsIn(last, area);
        return {a.origin.x, width - b.origin.x - b.size.width};
    }
    static void expectCentred(Free space, const std::string& what) {
        EXPECT_NEAR(space.left, space.right, 1.01) << what;
        EXPECT_GE(space.right, 0) << what << " is cut off";
    }

    /// The cards of the first row
    GtkWidget* lastOfFirstRow() const {
        const float y = boundsIn(card(0), flowBox()).origin.y;
        int last = 0;
        while (card(last + 1) && boundsIn(card(last + 1), flowBox()).origin.y == y) {
            ++last;
        }
        return card(last);
    }

    gboolean overlayScrolling = true;
};

TEST_F(SidebarLayoutGtkTest, pageCardsAreCentred) {
    for (const size_t count: {1U, 2U, 3U, 8U}) {
        makePages(count);
        for (const int width: {180, 270, 420}) {
            setWidth(width);
            for (const bool overlay: {true, false}) {
                useOverlayScrolling(overlay);
                const std::string what = std::to_string(count) + " pages, width " + std::to_string(width) +
                                         (overlay ? ", overlay scrollbar" : ", classic scrollbar");
                expectCentred(freeSpace(card(0), lastOfFirstRow()), what);
            }
        }
    }
}

TEST_F(SidebarLayoutGtkTest, layerRowsAreCentred) {
    for (const char* names: {"A", "ABCDEFGHIJKLMNOPQRSTUVW"}) {
        makeLayers(names);
        for (const int width: {180, 420}) {
            setWidth(width);
            for (const bool overlay: {true, false}) {
                useOverlayScrolling(overlay);
                const std::string what = std::string(names) + ", width " + std::to_string(width) +
                                         (overlay ? ", overlay scrollbar" : ", classic scrollbar");
                expectCentred(freeSpace(row(0), row(0)), what);
            }
        }
    }
}

/// Tabs above, content, actions below: they start and end at the same distance from the edges
TEST_F(SidebarLayoutGtkTest, buttonRowsAndContentAreAligned) {
    makeLayers("ABC");
    for (const int width: {180, 420}) {
        setWidth(width);
        const auto rowSpace = freeSpace(row(0), row(0));
        const auto tabs =
                freeSpace(gtk_widget_get_next_sibling(gtk_widget_get_first_child(shown("bxSidebarTopActions"))),
                          shown("buttonCloseSidebar"));
        EXPECT_EQ(tabs.left, rowSpace.left) << width;
        EXPECT_EQ(tabs.right, rowSpace.right) << width;

        GtkWidget* actions = gtk_widget_get_ancestor(
                findWidget(shown("sidebarContents"),
                           [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w) && gtk_widget_get_mapped(w); }),
                GTK_TYPE_BOX);
        const auto actionSpace = freeSpace(gtk_widget_get_first_child(actions), gtk_widget_get_last_child(actions));
        EXPECT_EQ(actionSpace.left, rowSpace.left) << width;
        EXPECT_EQ(actionSpace.right, rowSpace.right) << width;
    }
}

TEST_F(SidebarLayoutGtkTest, resizeHandleCoversNothing) {
    makePages(30);
    for (const bool right: {false, true}) {
        control->getSettings()->setSidebarOnRight(right);
        setWidth(180);
        GtkWidget* root = GTK_WIDGET(control->getGtkWindow());
        const auto handle = boundsIn(shown("sidebarResizeHandle"), root);
        EXPECT_GE(handle.size.width, 8);
        for (GtkWidget* other: {scrollerOf(flowBox()), shown("buttonCloseSidebar"), shown("canvasOverlay")}) {
            const auto bounds = boundsIn(other, root);
            graphene_rect_t common{};
            EXPECT_FALSE(graphene_rect_intersection(&handle, &bounds, &common) && common.size.width > 0)
                    << gtk_widget_get_name(other) << (right ? " right" : " left");
        }
    }
}

}  // namespace
