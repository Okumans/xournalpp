/*
 * Xournal++
 *
 * Preferences may be resized to 360 px: every page has to fit there
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>

#include "../control/ToolFixture.h"
#include "gui/dialog/SettingsDialog.h"

namespace {
class SettingsNarrowGtkTest: public ::testing::Test, public ToolFixture {};

void collectPages(GtkWidget* w, std::vector<AdwPreferencesPage*>& pages) {
    if (ADW_IS_PREFERENCES_PAGE(w)) {
        pages.push_back(ADW_PREFERENCES_PAGE(w));
    }
    for (auto* c = gtk_widget_get_first_child(w); c; c = gtk_widget_get_next_sibling(c)) {
        collectPages(c, pages);
    }
}

TEST_F(SettingsNarrowGtkTest, everyPageFitsTheNarrowestWindow) {
    setUp();
    auto* dialog = new SettingsDialog(&paths, control->getSettings(), control.get(), {});
    GtkWindow* window = dialog->getWindow();
    // A dialog of another window: the compositor of the tests makes every other window fill the screen
    auto* parent = GTK_WINDOW(gtk_window_new());
    gtk_window_present(parent);
    for (int i = 0; i < 100; ++i) {
        pump();
        g_usleep(2000);
    }
    gtk_window_set_transient_for(window, parent);
    gtk_window_set_default_size(window, 360, 640);
    gtk_window_present(window);
    pump();

    auto end = [&] {
        gtk_window_destroy(window);
        delete dialog;  // Before its parent: the window is only gone with the builder of the dialog
        gtk_window_destroy(parent);
        pump();
        tearDown();
    };
    for (int i = 0; i < 100 && gtk_widget_get_width(GTK_WIDGET(window)) == 0; ++i) {
        pump();
        g_usleep(2000);
    }
    if (const int width = gtk_widget_get_width(GTK_WIDGET(window)); width > 360) {
        end();
        GTEST_SKIP() << "The compositor made the window " << width << " px wide";
    }

    std::vector<AdwPreferencesPage*> pages;
    collectPages(GTK_WIDGET(window), pages);
    ASSERT_GT(pages.size(), 10U);

    for (auto* page: pages) {
        adw_preferences_window_set_visible_page(ADW_PREFERENCES_WINDOW(window), page);
        for (int i = 0; i < 20; ++i) {
            pump();
            g_usleep(2000);
        }
        if (!gtk_widget_get_mapped(GTK_WIDGET(page))) {
            continue;  // The search page is not one of the preference pages
        }
        int minimum = 0;
        gtk_widget_measure(GTK_WIDGET(page), GTK_ORIENTATION_HORIZONTAL, -1, &minimum, nullptr, nullptr, nullptr);
        EXPECT_LE(minimum, 360) << adw_preferences_page_get_title(page);
        EXPECT_LE(gtk_widget_get_width(GTK_WIDGET(page)), 360) << adw_preferences_page_get_title(page);
    }

    end();
}
}  // namespace
