/*
 * Xournal++
 *
 * GTK starts without reading the theme of the desktop, and the program still looks as libadwaita draws it, also for the
 * programs which it starts later: they must not get the variable which did that.
 *
 * Each case runs in a process of its own, as GTK is initialised once for each process.
 *
 * @license GNU GPLv2 or later
 */

#include <cstdio>
#include <cstdlib>
#include <string>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "gui/StartGtk.h"

namespace {

void settle() {
    const gint64 end = g_get_monotonic_time() + 300 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, false);
    }
}

/// Ends the process: 0 if the variable is as it was before and a button is as high as libadwaita makes it
[[noreturn]] void startAndCheck(const char* userTheme) {
    if (userTheme) {
        g_setenv("GTK_THEME", userTheme, true);
    } else {
        g_unsetenv("GTK_THEME");
    }
    xoj::gui::initGtkWithoutDesktopTheme();
    adw_init();

    const char* theme = g_getenv("GTK_THEME");
    GtkWidget* window = gtk_window_new();
    GtkWidget* button = gtk_button_new_with_label("Button");
    gtk_window_set_child(GTK_WINDOW(window), button);
    gtk_window_present(GTK_WINDOW(window));
    int height = 0;
    gtk_widget_measure(button, GTK_ORIENTATION_VERTICAL, -1, &height, nullptr, nullptr, nullptr);

    const bool variableKept = g_strcmp0(theme, userTheme) == 0;
    // With the user's theme libadwaita leaves the style to it. Without one, a button of no style at all is as high as
    // its text, which is well below 30
    const bool styled = userTheme || height >= 30;
    // Light and dark can still be changed while the program runs
    AdwStyleManager* styles = adw_style_manager_get_default();
    GdkRGBA light{}, dark{};
    adw_style_manager_set_color_scheme(styles, ADW_COLOR_SCHEME_FORCE_LIGHT);
    settle();
    gtk_widget_get_color(button, &light);
    adw_style_manager_set_color_scheme(styles, ADW_COLOR_SCHEME_FORCE_DARK);
    settle();
    gtk_widget_get_color(button, &dark);
    const bool follows = userTheme || !gdk_rgba_equal(&light, &dark);

    std::fprintf(stderr, "GTK_THEME=%s, button height %d, dark %s\n", theme ? theme : "(unset)", height,
                 follows ? "follows" : "does not follow");
    std::exit(variableKept && styled && follows ? 0 : 1);
}

class StartGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!g_getenv("WAYLAND_DISPLAY") && !g_getenv("DISPLAY")) {
            GTEST_SKIP() << "Requires a display";
        }
        GTEST_FLAG_SET(death_test_style, "threadsafe");
    }
};

}  // namespace

TEST_F(StartGtkTest, libadwaitaStylesTheProgramAndTheVariableIsGone) {
    EXPECT_EXIT(startAndCheck(nullptr), ::testing::ExitedWithCode(0), "");
}

TEST_F(StartGtkTest, aThemeOfTheUserIsKept) {
    EXPECT_EXIT(startAndCheck("HighContrast"), ::testing::ExitedWithCode(0), "");
}
