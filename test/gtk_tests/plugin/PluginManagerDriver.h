/*
 * Xournal++
 *
 * Clicks in the plugin manager
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../control/ToolFixture.h"
#include "control/Control.h"
#include "plugin/PluginController.h"

#ifdef ENABLE_PLUGINS

/// The first widget in `root`, itself included, which `matches`. nullptr if there is none
template <class Matches>
GtkWidget* findWidget(GtkWidget* root, const Matches& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* found = findWidget(child, matches)) {
            return found;
        }
    }
    return nullptr;
}

/// The plugin manager which is open while this object is there
class PluginManagerDriver {
public:
    explicit PluginManagerDriver(Control* control) {
        control->getPluginController()->showPluginManager();
        ToolFixture::pump();
        GListModel* windows = gtk_window_get_toplevels();
        for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
            if (gtk_widget_get_name(GTK_WIDGET(w)) == std::string("pluginDialog")) {
                window = w;
            }
            g_object_unref(w);
        }
        EXPECT_TRUE(window);
    }
    ~PluginManagerDriver() { close(); }
    PluginManagerDriver(const PluginManagerDriver&) = delete;
    PluginManagerDriver& operator=(const PluginManagerDriver&) = delete;

    GtkWindow* getWindow() const { return window; }

    void close() {
        if (window) {
            gtk_window_destroy(window);
            window = nullptr;
            ToolFixture::pump();
        }
    }

    /// The row of the plugin with this name
    GtkWidget* row(const std::string& name) const {
        GtkWidget* found = findWidget(GTK_WIDGET(window), [&](GtkWidget* w) {
            return ADW_IS_EXPANDER_ROW(w) && adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w)) == name;
        });
        EXPECT_TRUE(found) << name;
        return found;
    }

    /// The switch beside the name, not one of the details
    GtkSwitch* stateSwitch(const std::string& name) const {
        return GTK_SWITCH(findWidget(row(name), [](GtkWidget* w) {
            return GTK_IS_SWITCH(w) && !gtk_widget_get_ancestor(w, ADW_TYPE_SWITCH_ROW);
        }));
    }
    bool isOn(const std::string& name) const { return gtk_switch_get_active(stateSwitch(name)); }
    void setOn(const std::string& name, bool on) const {
        gtk_switch_set_active(stateSwitch(name), on);
        ToolFixture::pump();
    }

    /// Clicks "Switch on" on an open permission question dialog (if one appeared)
    void confirmEnable() const {
        GListModel* windows = gtk_window_get_toplevels();
        AdwMessageDialog* question = nullptr;
        for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
            auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
            if (ADW_IS_MESSAGE_DIALOG(w) && adw_message_dialog_has_response(ADW_MESSAGE_DIALOG(w), "enable")) {
                question = ADW_MESSAGE_DIALOG(w);
            }
            g_object_unref(w);
        }
        if (question) {
            adw_message_dialog_response(question, "enable");
            ToolFixture::pump();
        }
    }

private:
    GtkWindow* window = nullptr;
};

#endif
