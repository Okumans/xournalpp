/*
 * Xournal++
 *
 * GTK integration tests: saving while the document is replaced, restoring the emergency save, and paths in the title
 *
 * @license GNU GPLv2 or later
 */

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "control/Control.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/SaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "undo/UndoRedoHandler.h"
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

/// Writes a notebook with that many pages
void writeNotebook(const fs::path& path, size_t pages) {
    DocumentHandler handler;
    Document doc(&handler);
    for (size_t i = 0; i < pages; ++i) {
        doc.addPage(std::make_shared<XojPage>(300, 400));
    }
    SaveHandler saver;
    saver.prepareSave(&doc, path);
    saver.saveTo(path);
    ASSERT_EQ(saver.getErrorMessage(), "");
}

class SaveTargetsGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_save_targets";
        fs::remove_all(dir);
        fs::create_directories(dir);
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SaveTargetsGtkTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));

        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        control->getSettings()->setLastSavePath(dir);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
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
        control->openFileWithoutSavingTheCurrentDocument(file, false, -1, [done](bool) { *done = true; });
        runMainLoop(300);
        ASSERT_TRUE(*done);
    }

    fs::path documentPath() {
        Document* doc = control->getDocument();
        doc->lock_shared();
        fs::path path = doc->getFilepath();
        doc->unlock_shared();
        return path;
    }

    fs::path dir;
    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

#ifndef _WIN32
// Control::close() waits for a running job, so the user cannot do this. Here the document is replaced without it
TEST_F(SaveTargetsGtkTest, aDocumentOpenedDuringASaveKeepsItsOwnPathAndState) {
    const fs::path first = dir / "first.xopp";
    const fs::path second = dir / "second.xopp";
    writeNotebook(first, 1);
    writeNotebook(second, 3);
    open(first);

    // The job writes to "<target>.tmp" first: as a FIFO it holds the job until the other end is opened
    const fs::path temp = fs::path(first) += ".tmp";
    ASSERT_EQ(mkfifo(temp.c_str(), 0600), 0);
    control->getScheduler()->start();
    const auto done = std::make_shared<bool>(false);  // for a late callback
    control->save([done](bool) { *done = true; });
    g_usleep(300000);  // The job is in the write now

    // Opening waits for the running job, inside the XournalView: the job is let go from another thread
    std::thread release([&temp] {
        g_usleep(500000);
        const int reader = ::open(temp.c_str(), O_RDONLY);
        // What the job renames over the target in the end
        fs::remove(temp);
        std::ofstream(temp) << "written";
        char buffer[4096];
        while (::read(reader, buffer, sizeof(buffer)) > 0) {}
        ::close(reader);
    });
    open(second);
    release.join();
    for (int i = 0; i < 200 && !*done; ++i) {
        runMainLoop(20);
    }
    ASSERT_TRUE(*done);

    EXPECT_EQ(documentPath(), second) << "the next save would write the new document over the old file";
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged()) << "the saved state of the old document was applied";
}

TEST_F(SaveTargetsGtkTest, aPathWhichIsNotUtf8IsShownReadably) {
    Document* doc = control->getDocument();
    doc->lock();
    doc->setFilepath(dir / "caf\xe9" / "n\xf6te.xopp");
    doc->unlock();
    control->getSettings()->setFilepathInTitlebarShown(true);
    control->updateWindowTitle();
    const char* title = gtk_window_get_title(control->getGtkWindow());
    ASSERT_NE(title, nullptr);
    EXPECT_TRUE(g_utf8_validate(title, -1, nullptr)) << title;
    EXPECT_NE(std::string(title).find("te.xopp"), std::string::npos) << title;
}
#endif

// A "Save As" dialog is answered for the document it was opened for, or not at all
TEST_F(SaveTargetsGtkTest, aSaveRequestedForAReplacedDocumentWritesNothing) {
    const fs::path second = dir / "second.xopp";
    const fs::path chosen = dir / "chosen.xopp";
    writeNotebook(second, 3);
    Document* doc = control->getDocument();
    const uint64_t first = doc->getContentId();
    open(second);
    ASSERT_NE(doc->getContentId(), first);

    control->getScheduler()->start();
    const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
    auto* job = new SaveJob(control.get(), [saved](bool ok) { *saved = ok; }, chosen, first);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    for (int i = 0; i < 100 && !*saved; ++i) {
        runMainLoop(20);
    }
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_FALSE(fs::exists(chosen));
    EXPECT_EQ(documentPath(), second);
}

// A failed "Save As" (here: a target which cannot be replaced) leaves the document at its own file
TEST_F(SaveTargetsGtkTest, aFailedSaveAsKeepsTheDocumentPath) {
    const fs::path own = dir / "own.xopp";
    writeNotebook(own, 1);
    open(own);
    const fs::path blocked = dir / "blocked.xopp";
    fs::create_directories(blocked);
    std::ofstream(blocked / "keep") << "keep";

    control->getScheduler()->start();
    const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
    auto* job = new SaveJob(control.get(), [saved](bool ok) { *saved = ok; }, blocked);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    for (int i = 0; i < 100 && !*saved; ++i) {
        runMainLoop(20);
    }
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_EQ(documentPath(), own);
}

TEST_F(SaveTargetsGtkTest, restoringTheEmergencySaveKeepsTheFolderForTheNextSave) {
    const fs::path file = Util::getConfigFile("emergencysave.xopp");
    writeNotebook(file, 2);
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->restoreWork({{file}, {}, std::nullopt}, [loaded](RestoredWork* failed) { *loaded = !failed; });
    runMainLoop(300);
    ASSERT_TRUE(*loaded);
    EXPECT_EQ(control->getSettings()->getLastSavePath(), dir);
    std::error_code ec;
    fs::remove(file, ec);
}

// Opening a file which cannot be opened leaves the open document alone, saved or not
TEST_F(SaveTargetsGtkTest, aFileWhichIsGoneDoesNotReplaceTheOpenDocument) {
    const fs::path own = dir / "own.xopp";
    writeNotebook(own, 2);
    open(own);
    const uint64_t before = control->getDocument()->getContentId();

    const auto loaded = std::make_shared<std::optional<bool>>();  // for a late callback
    control->openFileWithoutSavingTheCurrentDocument(dir / "gone.xopp", false, -1, [loaded](bool ok) { *loaded = ok; });
    runMainLoop();
    EXPECT_EQ(*loaded, std::optional<bool>(false));
    EXPECT_EQ(control->getDocument()->getContentId(), before);
    EXPECT_EQ(documentPath(), own);
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

TEST_F(SaveTargetsGtkTest, aDamagedPictureDoesNotReplaceTheOpenDocument) {
    const fs::path own = dir / "own.xopp";
    writeNotebook(own, 2);
    open(own);
    std::ofstream(dir / "damaged.png") << "no picture";

    const auto loaded = std::make_shared<std::optional<bool>>();  // for a late callback
    control->openFileWithoutSavingTheCurrentDocument(dir / "damaged.png", false, -1,
                                                     [loaded](bool ok) { *loaded = ok; });
    runMainLoop();
    EXPECT_EQ(*loaded, std::optional<bool>(false));
    EXPECT_EQ(documentPath(), own);
    EXPECT_EQ(control->getDocument()->getPageCount(), 2U);
}

// At the start of the program there is no document yet, but there has to be one afterwards
TEST_F(SaveTargetsGtkTest, aFileWhichCannotBeOpenedLeavesAnEmptyDocumentIfThereWasNone) {
    std::ofstream(dir / "damaged.xopp") << "no notebook";
    std::ofstream(dir / "damaged.pdf") << "no PDF";
    for (const char* name: {"gone.xopp", "damaged.xopp", "damaged.pdf"}) {
        SCOPED_TRACE(name);
        control->close([](bool) {}, true);  // there is nothing to save
        ASSERT_EQ(control->getDocument()->getPageCount(), 0U);
        control->openFileWithoutSavingTheCurrentDocument(dir / name, false, -1, [](bool) {});
        runMainLoop();
        EXPECT_EQ(control->getDocument()->getPageCount(), 1U);
        EXPECT_TRUE(documentPath().empty());
    }
}

#ifndef _WIN32
// 255 bytes is what a name may have, "~", ".tmp" and ".autosave.xopp" not included
TEST_F(SaveTargetsGtkTest, theLongestNameCanBeSavedAndAutosaved) {
    const fs::path own = dir / (std::string(250, 'n') + ".xopp");
    std::string thai;
    for (int i = 0; i < 83; ++i) {
        thai += "\u0e01";
    }
    const fs::path other = dir / (thai + ".xopp");
    control->getScheduler()->start();
    for (const auto& target: {own, other}) {
        for (int round = 0; round < 2; ++round) {                        // The second one makes a backup of the first
            const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
            auto* job = new SaveJob(
                    control.get(), [saved](bool ok) { *saved = ok; }, round ? std::nullopt : std::optional(target));
            control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
            job->unref();
            for (int i = 0; i < 100 && !*saved; ++i) {
                runMainLoop(20);
            }
            EXPECT_EQ(*saved, std::optional<bool>(true));
        }
        EXPECT_TRUE(fs::exists(target));

        const auto files = [&] { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); };
        const auto before = files();
        control->insertNewPage(0);  // The autosave of a saved document is deleted at once
        auto* autosave = new AutosaveJob(control.get());
        control->getScheduler()->addJob(autosave, JOB_PRIORITY_NONE);
        autosave->unref();
        for (int i = 0; i < 100 && files() == before; ++i) {
            runMainLoop(20);
        }
        EXPECT_EQ(files(), before + 1);
        control->deleteLastAutosaveFile();
        EXPECT_EQ(files(), before);
    }
}
#endif

}  // namespace
