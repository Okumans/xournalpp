/*
 * Xournal++
 *
 * What the preferences window saves when it is closed
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <vector>

#include <adwaita.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../control/ToolFixture.h"
#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/dialog/SettingsDialog.h"

#include "WaitFor.h"

namespace {
class SettingsDialogApplyGtkTest: public ::testing::Test, public ToolFixture {};

/// Waits until the main loop has got round to idle work, which can take a while when a window has just come up
bool waitForIdle() {
    bool idle = false;
    g_idle_add_once(+[](gpointer flag) { *static_cast<bool*>(flag) = true; }, &idle);
    return xoj::test::waitFor([&idle] { return idle; }, 20);
}

/// A busy computer can deliver the first key press before the main loop has had an idle moment since the window came up
TEST_F(SettingsDialogApplyGtkTest, aChangeMadeAsSoonAsTheWindowIsUpIsSaved) {
    setUp();
    control->getSettings()->setAutosaveEnabled(false);
    auto dialog =
            std::make_unique<SettingsDialog>(&paths, control->getSettings(), control.get(), std::vector<fs::path>{});
    GtkWindow* window = dialog->getWindow();
    gtk_window_present(window);

    // No main loop in between. The first keyboard focus is on the Autosave row
    GtkWidget* focus = gtk_window_get_focus(window);
    ASSERT_NE(focus, nullptr);
    GtkWidget* autosave = gtk_widget_get_ancestor(focus, ADW_TYPE_SWITCH_ROW);
    ASSERT_NE(autosave, nullptr);
    adw_switch_row_set_active(ADW_SWITCH_ROW(autosave), true);

    ASSERT_TRUE(waitForIdle());
    gtk_window_close(window);
    EXPECT_TRUE(control->getSettings()->isAutosaveEnabled());

    dialog.reset();
    tearDown();
}

/// Filling in the window is not a change by the user
TEST_F(SettingsDialogApplyGtkTest, closingAnUntouchedWindowSavesNothing) {
    setUp();
    bool saved = false;
    auto dialog = std::make_unique<SettingsDialog>(&paths, control->getSettings(), control.get(),
                                                   std::vector<fs::path>{}, [&saved] { saved = true; });
    GtkWindow* window = dialog->getWindow();
    gtk_window_present(window);
    ASSERT_TRUE(waitForIdle());
    gtk_window_close(window);
    EXPECT_FALSE(saved);

    dialog.reset();
    tearDown();
}
}  // namespace
