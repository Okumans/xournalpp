/*
 * Xournal++
 *
 * The preferences with a page which was added after they were built: found by the search, and closed with the others
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../control/ToolFixture.h"
#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/dialog/SettingsDialog.h"

#include "WaitFor.h"

namespace {

template <class Matches>
GtkWidget* find(GtkWidget* root, const Matches& matches) {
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

class SettingsAddedPageGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        setUp();
        control->getSettings()->setAutosaveEnabled(false);
        dialog = std::make_unique<SettingsDialog>(&paths, control->getSettings(), control.get(),
                                                  std::vector<fs::path>{}, [this] { applied = true; });
        gtk_window_present(dialog->getWindow());
        pump();
        page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
        adw_preferences_page_set_title(page, "Added");
        auto* group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
        row = adw_switch_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Quuxify");
        adw_preferences_group_add(group, row);
        adw_preferences_page_add(page, group);
        adw_preferences_window_add(ADW_PREFERENCES_WINDOW(dialog->getWindow()), page);
        pump();
    }
    void TearDown() override {
        dialog.reset();
        tearDown();
    }

    std::unique_ptr<SettingsDialog> dialog;
    AdwPreferencesPage* page = nullptr;
    GtkWidget* row = nullptr;
    bool applied = false;
};

TEST_F(SettingsAddedPageGtk, theSearchFindsItsRows) {
    auto* root = GTK_WIDGET(dialog->getWindow());
    GtkWidget* button = find(root, [](GtkWidget* w) {
        const char* icon = GTK_IS_TOGGLE_BUTTON(w) ? gtk_button_get_icon_name(GTK_BUTTON(w)) : nullptr;
        return icon && std::string(icon) == "edit-find-symbolic";
    });
    ASSERT_TRUE(button);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), true);
    pump();
    GtkWidget* entry = find(root, [](GtkWidget* w) { return GTK_IS_SEARCH_ENTRY(w); });
    ASSERT_TRUE(entry);
    gtk_editable_set_text(GTK_EDITABLE(entry), "quux");
    const auto isResult = [this](GtkWidget* w) {
        return w != row && ADW_IS_ACTION_ROW(w) && gtk_widget_get_mapped(w) &&
               std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "Quuxify";
    };
    EXPECT_TRUE(xoj::test::waitFor([&]() { return find(root, isResult) != nullptr; }));
}

TEST_F(SettingsAddedPageGtk, itsChangesAreNoneOfTheBuiltInOnes) {
    adw_switch_row_set_active(ADW_SWITCH_ROW(row), true);
    gtk_window_close(dialog->getWindow());
    pump();
    EXPECT_FALSE(applied);
}

TEST_F(SettingsAddedPageGtk, theBuiltInChangesAreAppliedWithItToo) {
    adw_preferences_window_set_visible_page(ADW_PREFERENCES_WINDOW(dialog->getWindow()), page);
    GtkWidget* autosave = find(GTK_WIDGET(dialog->getWindow()), [](GtkWidget* w) {
        const char* id = gtk_buildable_get_buildable_id(GTK_BUILDABLE(w));
        return id && std::string(id) == "cbAutosave";
    });
    ASSERT_TRUE(autosave);
    adw_switch_row_set_active(ADW_SWITCH_ROW(autosave), true);
    adw_preferences_window_remove(ADW_PREFERENCES_WINDOW(dialog->getWindow()), page);
    gtk_window_close(dialog->getWindow());
    pump();
    EXPECT_TRUE(applied);
    EXPECT_TRUE(control->getSettings()->isAutosaveEnabled());
}

}  // namespace
