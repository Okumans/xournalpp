/*
 * Xournal++
 *
 * The user is told where the settings file that could not be read is kept
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "util/PathUtil.h"

#include "filesystem.h"

namespace {

void runMainLoop(int milliseconds = 150) {
    const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
    const guint wakeUp = g_timeout_add(10, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUp);
}

std::vector<fs::path> brokenSettings() {
    std::vector<fs::path> res;
    for (const auto& entry: fs::directory_iterator(Util::getConfigFile("x").parent_path())) {
        if (entry.path().filename().string().starts_with("settings.xml.broken-")) {
            res.push_back(entry.path());
        }
    }
    return res;
}

TEST(UnreadableSettingsGtkTest, theMessageNamesTheCopy) {
    if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
        GTEST_SKIP() << "Requires a GTK display";
    }
    adw_init();
    const fs::path settingsFile = Util::getConfigFile("settings.xml");
    fs::create_directories(settingsFile.parent_path());
    std::ofstream(settingsFile) << "<?xml version=\"1.0\"?><settings><prop";

    GladeSearchpath paths;
    paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
    paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
    GtkApplication* app =
            gtk_application_new("com.github.xournalpp.UnreadableSettingsGtkTest", G_APPLICATION_NON_UNIQUE);
    ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
    {
        auto control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        auto window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        control->reportUnreadableSettings();
        runMainLoop();

        const auto copies = brokenSettings();
        EXPECT_EQ(copies.size(), 1U);
        std::string heading;
        GList* list = gtk_window_list_toplevels();
        for (GList* l = list; l; l = l->next) {
            if (ADW_IS_MESSAGE_DIALOG(l->data)) {
                heading = adw_message_dialog_get_heading(ADW_MESSAGE_DIALOG(l->data));
                gtk_window_destroy(GTK_WINDOW(l->data));
                break;
            }
        }
        g_list_free(list);
        if (copies.size() == 1) {
            EXPECT_NE(heading.find(copies[0].string()), std::string::npos) << heading;
        }
        window.reset();
        runMainLoop(30);
    }
    g_object_unref(app);
    std::error_code ec;
    fs::remove(settingsFile, ec);
    for (const fs::path& copy: brokenSettings()) {
        fs::remove(copy, ec);
    }
}

}  // namespace
