/*
 * Xournal++
 *
 * Tests: what a user does in the window in which a file is chosen
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "WaitFor.h"
#include "filesystem.h"

inline GtkWindow* findWindow(bool (*is)(GtkWindow*)) {
    GtkWindow* found = nullptr;
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(windows, i));
        if (gtk_widget_get_visible(GTK_WIDGET(w)) && is(w)) {
            found = w;
        }
        g_object_unref(w);
    }
    return found;
}

G_GNUC_BEGIN_IGNORE_DEPRECATIONS
/// The one which is open, or nullptr
inline GtkWindow* fileChooser() {
    return findWindow([](GtkWindow* w) -> bool { return GTK_IS_FILE_CHOOSER(w); });
}

/// Chooses the file. If it does not exist, the window has to be one for a new file
inline void answerChooser(const fs::path& path) {
    ASSERT_TRUE(xoj::test::waitFor([]() { return fileChooser() != nullptr; }));
    auto* chooser = GTK_FILE_CHOOSER(fileChooser());
    GFile* file = g_file_new_for_path(path.c_str());
    if (!fs::exists(path)) {
        GFile* parent = g_file_get_parent(file);
        gtk_file_chooser_set_current_folder(chooser, parent, nullptr);
        gtk_file_chooser_set_current_name(chooser, path.filename().c_str());
        g_object_unref(parent);
    } else {
        EXPECT_TRUE(gtk_file_chooser_set_file(chooser, file, nullptr));
    }
    xoj::test::waitFor([&]() {
        GFile* now = gtk_file_chooser_get_file(chooser);
        const bool there = now && g_file_equal(now, file);
        g_clear_object(&now);
        return there;
    });
    g_object_unref(file);
    gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_ACCEPT);
    ASSERT_TRUE(xoj::test::waitFor([]() { return !fileChooser(); }));
}
G_GNUC_END_IGNORE_DEPRECATIONS
