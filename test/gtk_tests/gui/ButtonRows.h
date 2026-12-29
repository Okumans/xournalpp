/*
 * Xournal++
 *
 * The preferences of a button of the pen, for tests of the tools which they list
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>

#include "control/Control.h"
#include "control/ToolHandler.h"
#include "control/settings/ButtonConfig.h"
#include "gui/GladeSearchpath.h"
#include "gui/dialog/ButtonConfigGui.h"
#include "util/raii/GObjectSPtr.h"

/// The preferences of one button, as its settings have it
class ButtonRows {
public:
    ButtonRows(GladeSearchpath& paths, Control& control):
            group(adw_preferences_group_new(), xoj::util::refsink),
            gui(&paths, group.get(), control.getSettings(), control.getToolHandler()->getToolRegistry(),
                BUTTON_STYLUS_ONE, false, "Stylus") {
        expander = find(group.get(), [](GtkWidget* w) { return ADW_IS_EXPANDER_ROW(w) != 0; });
    }
    std::string chosen() { return adw_expander_row_get_subtitle(ADW_EXPANDER_ROW(expander)); }

    /// Every entry of the list of tools, chosen one after the other: its text and its icon
    std::vector<std::pair<std::string, std::string>> entries() {
        GtkWidget* tools = find(group.get(), [](GtkWidget* w) {
            return ADW_IS_COMBO_ROW(w) && g_strcmp0(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w)), "Tool") == 0;
        });
        std::vector<std::pair<std::string, std::string>> out;
        if (!tools) {
            return out;
        }
        const guint count = g_list_model_get_n_items(adw_combo_row_get_model(ADW_COMBO_ROW(tools)));
        for (guint i = 0; i < count; ++i) {
            adw_combo_row_set_selected(ADW_COMBO_ROW(tools), i);
            // The icon of the chosen tool, in front of the button's row
            GtkWidget* image = find(expander, [](GtkWidget* w) {
                return GTK_IS_IMAGE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), "imgTool") == 0;
            });
            const char* icon = image ? gtk_image_get_icon_name(GTK_IMAGE(image)) : nullptr;
            out.emplace_back(chosen(), icon ? icon : "");
        }
        return out;
    }

private:
    static GtkWidget* find(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
        if (matches(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = find(c, matches)) {
                return found;
            }
        }
        return nullptr;
    }

    xoj::util::GObjectSPtr<GtkWidget> group;
    ButtonConfigGui gui;
    GtkWidget* expander = nullptr;
};
