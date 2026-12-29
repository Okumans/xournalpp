/*
 * Xournal++
 *
 * Finds the menus of the page and layer lists in the sidebar, and says what is in a menu
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "util/raii/GObjectSPtr.h"
#include "util/raii/GVariantSPtr.h"

#include "SidebarGtkFixture.h"

namespace xoj::sidebar_test {

/// The part of the sidebar with this class ("pages-sidebar", "layers-sidebar") which is on screen
inline GtkWidget* shownArea(GtkWidget* window, const char* cssClass) {
    GtkWidget* area = findWidget(window, [cssClass](GtkWidget* w) {
        return gtk_widget_has_css_class(w, cssClass) && gtk_widget_get_mapped(w);
    });
    EXPECT_NE(area, nullptr) << cssClass;
    return area;
}

/// The menu of a right click on a page or a layer: the first popover of the area
inline GtkWidget* contextMenuOf(GtkWidget* area) {
    for (GtkWidget* c = gtk_widget_get_first_child(area); c; c = gtk_widget_get_next_sibling(c)) {
        if (GTK_IS_POPOVER_MENU(c)) {
            return c;
        }
    }
    ADD_FAILURE() << "no context menu";
    return nullptr;
}

/// The menu behind the button at the end of the row of buttons
inline GtkWidget* moreMenuOf(GtkWidget* area) {
    GtkWidget* button = findWidget(area, [](GtkWidget* w) { return GTK_IS_MENU_BUTTON(w); });
    EXPECT_NE(button, nullptr);
    return button ? GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(button))) : nullptr;
}

/// The row of the background, below the list of the layers
inline GtkWidget* backgroundRow(GtkWidget* area) {
    return findWidget(area, [](GtkWidget* w) { return gtk_widget_has_css_class(w, "layer-background-row"); });
}

inline void rightClick(GtkWidget* widget) {
    ASSERT_NE(widget, nullptr);
    const FoundController click = findController(widget, GTK_TYPE_GESTURE_CLICK, [](GtkEventController* c) {
        return gtk_gesture_single_get_button(GTK_GESTURE_SINGLE(c)) == GDK_BUTTON_SECONDARY;
    });
    ASSERT_TRUE(click);
    g_signal_emit_by_name(click.controller, "pressed", 1, 5.0, 5.0);
    runMainLoop();
}

inline std::string textAttribute(GMenuModel* model, int item, const char* name) {
    const xoj::util::GVariantSPtr value(g_menu_model_get_item_attribute_value(model, item, name, G_VARIANT_TYPE_STRING),
                                        xoj::util::adopt);
    return value ? g_variant_get_string(value.get(), nullptr) : "";
}

/// "label = action" for each entry, "label >" for a submenu, "--" between sections and "[label]" for the heading of
/// one. As on screen: nothing is there for an empty section
inline void describe(GMenuModel* model, const std::string& indent, std::vector<std::string>& lines) {
    const size_t start = lines.size();
    for (int i = 0; i < g_menu_model_get_n_items(model); ++i) {
        const auto link = [&](const char* name) {
            return xoj::util::GObjectSPtr<GMenuModel>(g_menu_model_get_item_link(model, i, name), xoj::util::adopt);
        };
        const std::string label = textAttribute(model, i, G_MENU_ATTRIBUTE_LABEL);
        if (const auto section = link(G_MENU_LINK_SECTION)) {
            std::vector<std::string> inside;
            describe(section.get(), indent, inside);
            if (inside.empty()) {
                continue;
            }
            if (lines.size() > start) {
                lines.push_back(indent + "--");
            }
            if (!label.empty()) {
                lines.push_back(indent + "[" + label + "]");
            }
            lines.insert(lines.end(), inside.begin(), inside.end());
        } else if (const auto submenu = link(G_MENU_LINK_SUBMENU)) {
            lines.push_back(indent + label + " >");
            describe(submenu.get(), indent + "  ", lines);
        } else {
            lines.push_back(indent + label + " = " + textAttribute(model, i, G_MENU_ATTRIBUTE_ACTION));
        }
    }
}

inline std::vector<std::string> describe(GtkWidget* popover) {
    std::vector<std::string> lines;
    if (popover) {
        describe(gtk_popover_menu_get_menu_model(GTK_POPOVER_MENU(popover)), "", lines);
    }
    return lines;
}

}  // namespace xoj::sidebar_test
