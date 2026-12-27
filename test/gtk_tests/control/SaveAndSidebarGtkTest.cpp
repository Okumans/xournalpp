/*
 * Xournal++
 *
 * GTK integration tests: saving to a target that cannot be replaced, and the sidebar tab across document changes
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
#include <cairo-pdf.h>
#include <cairo.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/ScrollHandler.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/SaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/pages/PageController.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/sidebar/Sidebar.h"
#include "model/Document.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"

#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

void writePdf(const fs::path& path, size_t pages, bool bookmarks) {
    cairo_surface_t* s = cairo_pdf_surface_create(reinterpret_cast<const char*>(path.u8string().c_str()), 200, 260);
    cairo_t* cr = cairo_create(s);
    for (size_t i = 0; i < pages; ++i) {
        if (bookmarks) {
            const std::string attributes = "page=" + std::to_string(i + 1) + " pos=[0 0]";
            cairo_pdf_surface_add_outline(s, CAIRO_PDF_OUTLINE_ROOT, "Chapter", attributes.c_str(),
                                          static_cast<cairo_pdf_outline_flags_t>(0));
        }
        cairo_rectangle(cr, 20, 20, 60, 60);
        cairo_fill(cr);
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

class SaveAndSidebarGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_save_and_sidebar";
        fs::remove_all(dir);
        fs::create_directories(dir);
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SaveAndSidebarGtkTest.t" + std::to_string(++appCounter);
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

    void open(const fs::path& file) {
        const auto done = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([done] { return *done; }));
        runMainLoop();  // and what the sidebar and the window do about the new document
    }

    size_t tab() const { return control->getSidebar()->getSelectedTab(); }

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

constexpr size_t CONTENTS_TAB = 0;
constexpr size_t PAGES_TAB = 1;
constexpr size_t LAYERS_TAB = 2;

TEST_F(SaveAndSidebarGtkTest, ASaveThatCannotReplaceTheTargetIsAFailure) {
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

TEST_F(SaveAndSidebarGtkTest, AnAutosaveThatCannotReplaceItsFileIsReported) {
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

TEST_F(SaveAndSidebarGtkTest, TheSidebarKeepsItsTabWhileTheDocumentChanges) {
    writePdf(dir / "book.pdf", 3, true);
    writePdf(dir / "other.pdf", 2, true);
    open(dir / "book.pdf");
    ASSERT_EQ(tab(), CONTENTS_TAB) << "a document with bookmarks opens on them";

    control->getSidebar()->setSelectedTab(LAYERS_TAB);
    control->getPageController().rotatePages({0}, 90);
    ASSERT_TRUE(control->getUndoRedoHandler()->canUndo());
    runMainLoop();
    EXPECT_EQ(tab(), LAYERS_TAB) << "rotating";
    control->getUndoRedoHandler()->undo();
    runMainLoop();
    EXPECT_EQ(tab(), LAYERS_TAB) << "undoing a rotation";
    ASSERT_EQ(control->getPageController().insertPdfPages(dir / "other.pdf", {0}, 1), "");
    runMainLoop();
    EXPECT_EQ(tab(), LAYERS_TAB) << "inserting PDF pages";

    open(dir / "other.pdf");
    EXPECT_EQ(tab(), CONTENTS_TAB) << "another document";
}

}  // namespace
