/*
 * Xournal++
 *
 * Tests: what a user does with the rows of a form
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "gui/form/FormDialog.h"

#include "PluginManagerDriver.h"

#ifdef ENABLE_PLUGINS

/// The rows below `root`
class FormDriver {
public:
    explicit FormDriver(GtkWidget* root): root(root) {}

    GtkWidget* row(const std::string& label) const {
        GtkWidget* found = findWidget(root, [&](GtkWidget* w) {
            return ADW_IS_PREFERENCES_ROW(w) && adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w)) == label;
        });
        EXPECT_TRUE(found) << label;
        return found;
    }
    template <class Is>
    GtkWidget* inRow(const std::string& label, Is is) const {
        GtkWidget* found = findWidget(row(label), is);
        EXPECT_TRUE(found) << label;
        return found;
    }
    GtkWidget* button(const std::string& label, const std::string& icon) const {
        return inRow(label, [&](GtkWidget* w) {
            const char* name = GTK_IS_BUTTON(w) ? gtk_button_get_icon_name(GTK_BUTTON(w)) : nullptr;
            return name && icon == name;
        });
    }

    /// As typing does
    void type(const std::string& label, const std::string& text) const {
        gtk_editable_set_text(GTK_EDITABLE(row(label)), text.c_str());
        ToolFixture::pump();
    }
    std::string text(const std::string& label) const { return gtk_editable_get_text(GTK_EDITABLE(row(label))); }
    void turn(const std::string& label, bool on) const { adw_switch_row_set_active(ADW_SWITCH_ROW(row(label)), on); }
    bool isOn(const std::string& label) const { return adw_switch_row_get_active(ADW_SWITCH_ROW(row(label))); }
    void choose(const std::string& label, guint n) const { adw_combo_row_set_selected(ADW_COMBO_ROW(row(label)), n); }
    guint chosen(const std::string& label) const { return adw_combo_row_get_selected(ADW_COMBO_ROW(row(label))); }

    void enter(const std::string& label) const {
        g_signal_emit_by_name(inRow(label, [](GtkWidget* w) { return GTK_IS_TEXT(w); }), "activate");
        ToolFixture::pump();
    }

    /// What is written below the field, or "": nothing is wrong
    std::string message(const std::string& label) const {
        GtkWidget* below = gtk_widget_get_next_sibling(row(label));
        if (!below || !gtk_widget_get_visible(below)) {
            EXPECT_FALSE(gtk_widget_has_css_class(row(label), "error"));
            return "";
        }
        EXPECT_TRUE(gtk_widget_has_css_class(row(label), "error"));
        GtkWidget* text = findWidget(below, [](GtkWidget* w) { return GTK_IS_LABEL(w); });
        return text ? gtk_label_get_text(GTK_LABEL(text)) : "";
    }

    bool hasFocus(const std::string& label) const {
        GtkWidget* focus = gtk_root_get_focus(gtk_widget_get_root(root));
        return focus && (focus == row(label) || gtk_widget_is_ancestor(focus, row(label)));
    }

protected:
    GtkWidget* root;
};

inline GtkWindow* openFormDialog() {
    GtkWindow* found = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (g_object_get_data(G_OBJECT(w), "xoj-form-dialog")) {
            found = w;
        }
        g_object_unref(w);
    }
    return found;
}

/// The dialog which is open
class DialogDriver: public FormDriver {
public:
    DialogDriver(): FormDriver(GTK_WIDGET(openFormDialog())) { EXPECT_TRUE(root); }

    GtkWindow* window() const { return GTK_WINDOW(root); }
    GtkWidget* okButton() const {
        return findWidget(root, [](GtkWidget* w) {
            // A text has a hidden button of this class too, which has an icon
            return GTK_IS_BUTTON(w) && gtk_button_get_label(GTK_BUTTON(w)) &&
                   gtk_widget_has_css_class(w, "suggested-action");
        });
    }
    void ok() const {
        g_signal_emit_by_name(okButton(), "clicked");
        ToolFixture::pump();
    }
    /// As Escape and "Cancel"
    void close() const {
        gtk_window_close(window());
        ToolFixture::pump();
    }
};

#endif
