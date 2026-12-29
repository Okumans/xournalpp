/*
 * Xournal++
 *
 * The menus of the page and layer lists in the sidebar: the one of a right click, and the one behind the button
 *
 * @license GNU GPLv2 or later
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "SidebarGtkFixture.h"
#include "SidebarMenus.h"

using namespace xoj::sidebar_test;

namespace {

constexpr size_t LAYERSTACK_TAB = 3;

using Lines = std::vector<std::string>;

class SidebarMenusGtkTest: public SidebarGtkFixture {
protected:
    GtkWidget* pagesArea() const { return shownArea(gtkWindow(), "pages-sidebar"); }
    GtkWidget* layersArea() const { return shownArea(gtkWindow(), "layers-sidebar"); }
    GtkWidget* gtkWindow() const { return GTK_WIDGET(control->getGtkWindow()); }
};

TEST_F(SidebarMenusGtkTest, theMenusOfThePages) {
    makePages(3);
    EXPECT_EQ(
            describe(contextMenuOf(pagesArea())),
            (Lines{"Insert Page Before = win.new-page-before", "Insert Page After = win.new-page-after",
                   "Insert PDF Pages… = win.insert-pdf-pages", "Duplicate = win.duplicate-page", "--",
                   "Resize and Rotate >", "  Rotate 90° Clockwise = win.rotate-page-cw",
                   "  Rotate 90° Counter-Clockwise = win.rotate-page-ccw", "  Rotate 180° = win.rotate-page-180",
                   "  Resize and Rotate _Page… = win.paper-format", "--", "Move Up = win.move-page-towards-beginning",
                   "Move Down = win.move-page-towards-end", "--", "Export Selected Pages… = win.export-selected-pages",
                   "Print Selected Pages… = win.print-selected-pages", "--", "Delete = win.delete-page"}));
    EXPECT_EQ(describe(moreMenuOf(pagesArea())),
              (Lines{"Insert Page Before = win.new-page-before", "Insert PDF Pages… = win.insert-pdf-pages", "--",
                     "Rotate 90° Clockwise = win.rotate-page-cw", "Rotate 90° Counter-Clockwise = win.rotate-page-ccw",
                     "Rotate 180° = win.rotate-page-180", "Resize and Rotate _Page… = win.paper-format", "--",
                     "Move Up = win.move-page-towards-beginning", "Move Down = win.move-page-towards-end", "--",
                     "Export Selected Pages… = win.export-selected-pages",
                     "Print Selected Pages… = win.print-selected-pages"}));
}

TEST_F(SidebarMenusGtkTest, theMenusOfTheLayers) {
    makeLayers("ab");
    for (size_t tab: {LAYERS_TAB, LAYERSTACK_TAB}) {
        showTab(tab);
        EXPECT_EQ(
                describe(contextMenuOf(layersArea())),
                (Lines{"New Layer Above = win.layer-new-above-current", "New Layer Below = win.layer-new-below-current",
                       "Duplicate = win.layer-copy", "--", "Rename… = win.layer-rename", "--",
                       "Move Up = win.layer-move-up", "Move Down = win.layer-move-down",
                       "Merge Down = win.layer-merge-down", "--", "Delete = win.layer-delete"}));
        EXPECT_EQ(describe(moreMenuOf(layersArea())),
                  (Lines{"New Layer Below = win.layer-new-below-current", "Rename Layer… = win.layer-rename", "--",
                         "Move Layer Up = win.layer-move-up", "Move Layer Down = win.layer-move-down", "--",
                         "Show All Layers = win.layer-show-all", "Hide All Layers = win.layer-hide-all"}));
    }
}

TEST_F(SidebarMenusGtkTest, aRightClickOnAPageWhichIsNotChosenGoesThere) {
    makePages(4);
    pressKey(flowBox(), GDK_KEY_a, GDK_CONTROL_MASK);
    ASSERT_EQ(sidebar()->getSelectedPages().size(), 4u);
    rightClick(card(2));
    EXPECT_EQ(sidebar()->getSelectedPages().size(), 4u) << "one of the chosen ones: they stay chosen";
    EXPECT_TRUE(gtk_widget_get_visible(contextMenuOf(pagesArea())));

    pressKey(flowBox(), GDK_KEY_Escape);
    rightClick(card(3));
    EXPECT_TRUE(sidebar()->getSelectedPages().empty());
    EXPECT_EQ(control->getCurrentPageNo(), 3u);
}

TEST_F(SidebarMenusGtkTest, theBackgroundHasAMenuOfItsOwn) {
    makeLayers("ab");
    const Layer::Index before = layers()->getCurrentLayerId();
    rightClick(backgroundRow(layersArea()));
    EXPECT_FALSE(gtk_widget_get_visible(contextMenuOf(layersArea())));
    EXPECT_EQ(layers()->getCurrentLayerId(), before);

    rightClick(row(1));
    EXPECT_TRUE(gtk_widget_get_visible(contextMenuOf(layersArea())));
    EXPECT_EQ(layers()->getCurrentLayerId(), 1u);
}

}  // namespace
