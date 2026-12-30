/*
 * Xournal++
 *
 * GTK integration tests: saving to a target that cannot be replaced
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/SaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "undo/UndoRedoHandler.h"

#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

class FailedSaveGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_failed_save";
        fs::remove_all(dir);
        fs::create_directories(dir);
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.FailedSaveGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        control->setShowSidebar(true);
        control->getScheduler()->start();
        runMainLoop();
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
            runMainLoop(30);
        }
        window.reset();
        runMainLoop(30);
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    /// A directory with a file in it where the document is to be written: nothing can replace it
    fs::path blockedTarget(const char* name) {
        const fs::path target = dir / name;
        fs::create_directories(target);
        std::ofstream(target / "keep") << "keep";
        return target;
    }

    fs::path dir;
    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

TEST_F(FailedSaveGtkTest, ASaveThatCannotReplaceTheTargetIsAFailure) {
    for (bool backup: {false, true}) {
        const fs::path target = blockedTarget(backup ? "backup.xopp" : "plain.xopp");
        control->getDocument()->setFilepath(target);
        control->getDocument()->setCreateBackupOnSave(backup);
        control->getPageBackgroundChangeController()->insertNewPage(0);  // something to save

        const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
        auto* job = new SaveJob(control.get(), [saved](bool success) { *saved = success; });
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        ASSERT_TRUE(waitFor([saved] { return saved->has_value(); }));
        EXPECT_FALSE(**saved) << "backup " << backup;
        EXPECT_TRUE(control->getUndoRedoHandler()->isChanged()) << "backup " << backup;
        EXPECT_TRUE(fs::is_regular_file(target / "keep"));
        EXPECT_FALSE(fs::exists(fs::path(target) += ".tmp"));
        EXPECT_FALSE(fs::exists(fs::path(target) += "~"));
    }
}

TEST_F(FailedSaveGtkTest, AnAutosaveThatCannotReplaceItsFileIsReported) {
    control->getDocument()->setFilepath(dir / "doc.xopp");
    const auto windows = [] { return g_list_model_get_n_items(gtk_window_get_toplevels()); };
    const guint before = windows();
    auto* job = new AutosaveJob(control->getAutosave());
    blockedTarget(".doc.autosave.xopp");  // Only now: a name which is taken already is not chosen
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    waitFor([&] { return windows() > before; });

    EXPECT_GT(windows(), before) << "no error shown";
    EXPECT_TRUE(fs::is_regular_file(dir / ".doc.autosave.xopp" / "keep"));
}

}  // namespace
