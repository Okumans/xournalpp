/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * GTK's buttons for a color or a font, taken away while their window is open
 *
 * @license GNU GPLv2 or later
 */

#include <string>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "gui/widgets/DialogButtons.h"

#include "WaitFor.h"

using xoj::test::runMainLoop;

namespace {

struct Kind {
    const char* name;
    GtkWidget* (*make)();
};

const Kind COLOR{"color",
                 []() {
                     GtkWidget* button = gtk_color_dialog_button_new(gtk_color_dialog_new());
                     xoj::gui::keepWhileAsking(GTK_COLOR_DIALOG_BUTTON(button));
                     return button;
                 }};
const Kind FONT{"font",
                []() {
                    GtkWidget* button = gtk_font_dialog_button_new(gtk_font_dialog_new());
                    xoj::gui::keepWhileAsking(GTK_FONT_DIALOG_BUTTON(button));
                    return button;
                }};

guint windows() { return g_list_model_get_n_items(gtk_window_get_toplevels()); }

/// The newest window which is not this one
GtkWindow* otherWindow(GtkWindow* than) {
    GListModel* all = gtk_window_get_toplevels();
    for (guint i = g_list_model_get_n_items(all); i-- > 0;) {
        auto* w = static_cast<GtkWindow*>(g_list_model_get_item(all, i));
        g_object_unref(w);
        if (w != than && gtk_widget_get_visible(GTK_WIDGET(w))) {
            return w;
        }
    }
    return nullptr;
}

class DialogButtons: public ::testing::TestWithParam<Kind> {
protected:
    static void SetUpTestSuite() { ASSERT_TRUE(gtk_init_check()); }
    DialogButtons() {
        window = GTK_WINDOW(gtk_window_new());
        box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_window_set_child(window, box);
        button = GetParam().make();
        g_object_add_weak_pointer(G_OBJECT(button), &alive);
        alive = button;
        gtk_box_append(GTK_BOX(box), button);
        gtk_window_present(window);
        runMainLoop(200);
    }
    ~DialogButtons() override {
        if (alive) {
            g_object_remove_weak_pointer(G_OBJECT(alive), &alive);
        }
        gtk_window_destroy(window);
        runMainLoop(200);
    }
    GtkWidget* inner() const { return gtk_widget_get_first_child(button); }
    /// Opens the window of the button
    void press() {
        const guint before = windows();
        g_signal_emit_by_name(inner(), "clicked");
        runMainLoop(300);
        ASSERT_EQ(windows(), before + 1);
    }
    void respond(int response) {
        GtkWindow* dialog = otherWindow(window);
        ASSERT_TRUE(dialog);
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_dialog_response(GTK_DIALOG(dialog), response);
        G_GNUC_END_IGNORE_DEPRECATIONS
        runMainLoop(300);
    }

    GtkWindow* window = nullptr;
    GtkWidget* box = nullptr;
    GtkWidget* button = nullptr;
    gpointer alive = nullptr;
};

TEST_P(DialogButtons, staysUntilTheAnswerHasComeAndIsFreedThen) {
    press();
    const guint open = windows();
    gtk_box_remove(GTK_BOX(box), button);
    EXPECT_TRUE(alive) << "freed before the answer of its dialog";
    runMainLoop(500);
    EXPECT_EQ(windows(), open - 1) << "the window goes with the button";
    EXPECT_FALSE(alive) << "kept for good";
}

TEST_P(DialogButtons, isNotKeptIfItsWindowWasNeverOpened) {
    gtk_box_remove(GTK_BOX(box), button);
    runMainLoop(200);
    EXPECT_FALSE(alive);
}

TEST_P(DialogButtons, cannotBePressedWhileItsWindowIsOpenAndCanAfterwards) {
    press();
    EXPECT_FALSE(gtk_widget_get_sensitive(inner()));
    respond(GTK_RESPONSE_CANCEL);
    EXPECT_TRUE(gtk_widget_get_sensitive(inner()));
    press();
    respond(GTK_RESPONSE_OK);
    EXPECT_TRUE(gtk_widget_get_sensitive(inner()));
    gtk_box_remove(GTK_BOX(box), button);
    runMainLoop(200);
    EXPECT_FALSE(alive);
}

TEST_P(DialogButtons, goesWithItsWindowWhileTheOtherIsOpen) {
    press();
    gtk_window_destroy(window);
    runMainLoop(500);
    EXPECT_FALSE(alive);
    window = GTK_WINDOW(gtk_window_new());  // For the one which tears down
}

INSTANTIATE_TEST_SUITE_P(, DialogButtons, ::testing::Values(COLOR, FONT),
                         [](const auto& info) { return std::string(info.param.name); });

}  // namespace
