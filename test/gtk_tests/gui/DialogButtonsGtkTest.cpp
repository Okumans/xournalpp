/*
 * Xournal++
 *
 * This file is part of the Xournal UnitTests
 *
 * GTK's buttons for a color or a font, taken away while their window is open
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <tuple>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "gui/Builder.h"
#include "gui/GladeSearchpath.h"
#include "gui/widgets/DialogButtons.h"

#include "WaitFor.h"
#include "config-test.h"
#include "filesystem.h"

using xoj::test::runMainLoop;
using xoj::test::waitFor;

namespace {

struct Kind {
    const char* name;
    GtkWidget* (*make)();
};

const Kind COLOR{"color", []() {
                     GtkWidget* button = gtk_color_dialog_button_new(gtk_color_dialog_new());
                     xoj::gui::keepWhileAsking(GTK_COLOR_DIALOG_BUTTON(button));
                     return button;
                 }};
const Kind FONT{"font", []() {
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

/// A way in which the window of a dialog button goes. The first argument is the window of the dialog
struct Way {
    const char* name;
    void (*close)(GtkWindow* dialog, GtkWindow* parent, GtkWidget* box, GtkWidget* button);
};

/// What the close button and Escape of the window do. A user does it from a source of the main loop: GTK then reports
/// at once, while it still holds the window. Done from anywhere else, as a test does, the report comes later, after
/// GTK has destroyed the window, and destroys it a second time: see keepClosedChoosersUntilReported()
void closeButton(GtkWindow* dialog) { gtk_widget_activate_action(GTK_WIDGET(dialog), "window.close", nullptr); }
void escape(GtkWindow* dialog) { g_signal_emit_by_name(dialog, "close"); }

template <void (*close)(GtkWindow*)>
void fromTheMainLoop(GtkWindow* dialog, GtkWindow*, GtkWidget*, GtkWidget*) {
    // A timeout, not an idle: an idle waits for as long as the window draws itself
    g_timeout_add_once(0, +[](gpointer d) { close(GTK_WINDOW(d)); }, dialog);
}
template <void (*close)(GtkWindow*)>
void fromOutside(GtkWindow* dialog, GtkWindow*, GtkWidget*, GtkWidget*) {
    close(dialog);
}

const Way WAYS[] = {
        {"closeButton", &fromTheMainLoop<closeButton>},
        {"closeButtonOutsideTheMainLoop", &fromOutside<closeButton>},
        {"escape", &fromTheMainLoop<escape>},
        {"escapeOutsideTheMainLoop", &fromOutside<escape>},
        {"cancelButton",
         [](GtkWindow* dialog, GtkWindow*, GtkWidget*, GtkWidget*) {
             G_GNUC_BEGIN_IGNORE_DEPRECATIONS
             gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
             G_GNUC_END_IGNORE_DEPRECATIONS
         }},
        {"buttonRemoved", [](GtkWindow*, GtkWindow*, GtkWidget* box,
                             GtkWidget* button) { gtk_box_remove(GTK_BOX(box), button); }},
        {"parentDestroyed",
         [](GtkWindow*, GtkWindow* parent, GtkWidget*, GtkWidget*) { gtk_window_destroy(parent); }},
};

class DialogButtonsClosed: public ::testing::TestWithParam<std::tuple<Kind, Way>> {
protected:
    static void SetUpTestSuite() { ASSERT_TRUE(gtk_init_check()); }
};

TEST_P(DialogButtonsClosed, leavesNoWindowBehind) {
    const auto& [kind, way] = GetParam();
    const guint before = windows();
    auto* parent = GTK_WINDOW(gtk_window_new());
    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(parent, box);
    GtkWidget* button = kind.make();
    gtk_box_append(GTK_BOX(box), button);
    gtk_window_present(parent);
    runMainLoop(200);
    g_signal_emit_by_name(gtk_widget_get_first_child(button), "clicked");
    runMainLoop(300);
    ASSERT_EQ(windows(), before + 2);
    GtkWindow* dialog = otherWindow(parent);
    ASSERT_TRUE(dialog);
    // Data of an object goes when it is finalized, a weak pointer already at its first dispose
    bool freed = false;
    g_object_set_data_full(G_OBJECT(dialog), "freed", &freed, +[](gpointer d) { *static_cast<bool*>(d) = true; });

    way.close(dialog, parent, box, button);

    EXPECT_TRUE(waitFor([&] { return freed; }));
    if (std::string(way.name) != "parentDestroyed") {
        EXPECT_EQ(windows(), before + 1);
        gtk_window_destroy(parent);
        runMainLoop(200);
    }
    EXPECT_EQ(windows(), before);
}

INSTANTIATE_TEST_SUITE_P(, DialogButtonsClosed,
                         ::testing::Combine(::testing::Values(COLOR, FONT), ::testing::ValuesIn(WAYS)),
                         [](const auto& info) {
                             return std::string(std::get<0>(info.param).name) + "_" + std::get<1>(info.param).name;
                         });

/**
 * Every button for a color or a font of every .ui file is made safe by the loading itself, so that a new one cannot
 * be forgotten. GTK's own click asks without holding the button; ours holds it, which is what shows it here
 */
TEST(DialogButtonsOfUiFiles, holdTheirButtonWhileTheWindowIsOpen) {
    ASSERT_TRUE(gtk_init_check());
    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    const std::regex any("class=\"Gtk(Color|Font)DialogButton\"");
    const std::regex named("class=\"Gtk(?:Color|Font)DialogButton\" id=\"([^\"]+)\"");
    int checked = 0;
    for (const auto& entry: fs::directory_iterator(fs::path(PROJECT_SOURCE_DIR) / "ui")) {
        if (entry.path().extension() != ".ui") {
            continue;
        }
        std::stringstream content;
        content << std::ifstream(entry.path()).rdbuf();
        const std::string text = content.str();
        const auto count = std::distance(std::sregex_iterator(text.begin(), text.end(), any), std::sregex_iterator());
        if (count == 0) {
            continue;
        }
        const std::string file = entry.path().filename().string();
        SCOPED_TRACE(file);
        ASSERT_EQ(std::distance(std::sregex_iterator(text.begin(), text.end(), named), std::sregex_iterator()), count)
                << "a button without an id";
        Builder builder(&paths, file);
        for (auto it = std::sregex_iterator(text.begin(), text.end(), named); it != std::sregex_iterator(); ++it) {
            const std::string id = (*it)[1];
            SCOPED_TRACE(id);
            GtkWidget* button = builder.get(id);
            const guint before = G_OBJECT(button)->ref_count;
            const guint open = windows();
            g_signal_emit_by_name(gtk_widget_get_first_child(button), "clicked");
            runMainLoop(300);
            ASSERT_GT(windows(), open);
            EXPECT_GT(G_OBJECT(button)->ref_count, before) << "asked by GTK, which does not hold it";
            GtkWindow* dialog = otherWindow(nullptr);
            ASSERT_TRUE(dialog);
            G_GNUC_BEGIN_IGNORE_DEPRECATIONS
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
            G_GNUC_END_IGNORE_DEPRECATIONS
            runMainLoop(300);
            checked++;
        }
    }
    EXPECT_GE(checked, 12);
}

}  // namespace
