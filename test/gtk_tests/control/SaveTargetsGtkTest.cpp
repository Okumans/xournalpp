/*
 * Xournal++
 *
 * GTK integration tests: saving while the document is replaced, restoring the emergency save, and paths in the title
 *
 * @license GNU GPLv2 or later
 */

#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <adwaita.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "control/Control.h"
#include "control/PageBackgroundChangeController.h"
#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/files/WindowTitle.h"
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

#include "DocumentEdit.h"
#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

std::string bytesOf(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// The file chooser that is open, if any
GtkWindow* findFileChooser() {
    GtkWindow* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (GTK_IS_FILE_CHOOSER(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = GTK_WINDOW(l->data);
        }
    }
    g_list_free(list);
    return found;
}

/// Writes a notebook with that many pages
void writeNotebook(const fs::path& path, size_t pages) {
    DocumentHandler handler;
    Document doc(&handler);
    for (size_t i = 0; i < pages; ++i) {
        doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(300, 400));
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
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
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
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1,
                                                                             [done](bool) { *done = true; });
        ASSERT_TRUE(waitFor([done] { return *done; }));
        runMainLoop();  // and what the sidebar and the window do about the new document
    }

    /// What Ctrl+S does. @return the name which the user is asked to confirm; nothing if the job is done unasked
    std::optional<fs::path> nameAskedForBySave() {
        const auto done = std::make_shared<bool>(false);  // for a late callback
        control->getDocumentSaver().save([done](bool) { *done = true; });
        GtkWindow* chooser = nullptr;
        for (int i = 0; i < 250 && !chooser && !*done; ++i) {
            runMainLoop(20);
            chooser = findFileChooser();
        }
        if (!chooser) {
            return std::nullopt;
        }
        char* name = gtk_file_chooser_get_current_name(GTK_FILE_CHOOSER(chooser));
        fs::path res = name ? name : "";
        g_free(name);
        gtk_window_close(chooser);
        for (int i = 0; i < 250 && !*done; ++i) {
            runMainLoop(20);
        }
        EXPECT_TRUE(*done);
        return res;
    }

    /// Saves to `target`, as the file chooser does, or to the document's own file
    bool saveTo(std::optional<fs::path> target) {
        const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
        auto* job = new SaveJob(control.get(), [saved](bool ok) { *saved = ok; }, std::move(target));
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        for (int i = 0; i < 250 && !*saved; ++i) {
            runMainLoop(20);
        }
        EXPECT_TRUE(saved->has_value());
        return saved->value_or(false);
    }

    size_t filesInFolder() {
        return static_cast<size_t>(std::distance(fs::directory_iterator(dir), fs::directory_iterator()));
    }

    void autosave() {
        auto* job = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        for (int i = 0; i < 250 && control->getUndoRedoHandler()->isChangedAutosave(); ++i) {
            runMainLoop(20);
        }
        EXPECT_FALSE(control->getUndoRedoHandler()->isChangedAutosave());
    }

    void writePicture(const fs::path& path) {
        GdkPixbuf* pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, false, 8, 120, 80);
        gdk_pixbuf_fill(pixbuf, 0x336699ff);
        ASSERT_TRUE(gdk_pixbuf_save(pixbuf, path.string().c_str(), "png", nullptr, nullptr));
        g_object_unref(pixbuf);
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
    control->getDocumentSaver().save([done](bool) { *done = true; });
    g_usleep(300000);  // The job is in the write now

    // Opening waits for the running job, inside the XournalView: the job is let go from another thread
    std::thread release([&temp] {
        g_usleep(500000);
        // What the job syncs and renames over the target in the end. It has to be there before the job goes on: a job
        // which opens the FIFO again would wait for ever
        const fs::path held = fs::path(temp) += ".held";
        fs::rename(temp, held);
        std::ofstream(temp) << "written";
        // Does not wait for the job: without one, the first read says that nothing is written here
        const int reader = ::open(held.c_str(), O_RDONLY | O_NONBLOCK);
        char buffer[4096];
        ssize_t n = 0;
        while ((n = ::read(reader, buffer, sizeof(buffer))) > 0 || (n < 0 && errno == EAGAIN)) {
            if (n < 0) {
                g_usleep(1000);
            }
        }
        ::close(reader);
        fs::remove(held);
    });
    open(second);
    release.join();
    ASSERT_TRUE(waitFor([done] { return *done; }));

    EXPECT_EQ(documentPath(), second) << "the next save would write the new document over the old file";
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged()) << "the saved state of the old document was applied";
}

TEST_F(SaveTargetsGtkTest, aPathWhichIsNotUtf8IsShownReadably) {
    Document* doc = control->getDocument();
    doc->lock();
    doc->setFilepath(dir / "caf\xe9" / "n\xf6te.xopp");
    doc->unlock();
    control->getSettings()->setFilepathInTitlebarShown(true);
    control->getWindowTitle().update();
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
    ASSERT_TRUE(waitFor([saved] { return saved->has_value(); }));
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
    ASSERT_TRUE(waitFor([saved] { return saved->has_value(); }));
    EXPECT_EQ(*saved, std::optional<bool>(false));
    EXPECT_EQ(documentPath(), own);
}

TEST_F(SaveTargetsGtkTest, restoringTheEmergencySaveKeepsTheFolderForTheNextSave) {
    const fs::path file = Util::getConfigFile("emergencysave.xopp");
    writeNotebook(file, 2);
    const auto loaded = std::make_shared<bool>(false);  // for a late callback
    control->getWorkRecovery().restoreWork({{file}, {}, std::nullopt},
                                           [loaded](RestoredWork* failed) { *loaded = !failed; });
    ASSERT_TRUE(waitFor([loaded] { return *loaded; }));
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
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / "gone.xopp", false, -1,
                                                                         [loaded](bool ok) { *loaded = ok; });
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
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / "damaged.png", false, -1,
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
        control->getDocumentCloser().close([](bool) {}, true);  // there is nothing to save
        ASSERT_EQ(control->getDocument()->getPageCount(), 0U);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / name, false, -1, [](bool) {});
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
        control->getPageBackgroundChangeController()->insertNewPage(
                0);  // The autosave of a saved document is deleted at once
        ASSERT_TRUE(control->getUndoRedoHandler()->isChangedAutosave());
        auto* autosave = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(autosave, JOB_PRIORITY_NONE);
        autosave->unref();
        // Not only for a new file: the first one is temporary
        ASSERT_TRUE(waitFor([&] { return !control->getUndoRedoHandler()->isChangedAutosave(); }));
        EXPECT_EQ(files(), before + 1);
        control->getAutosave().deleteLastAutosaveFile();
        EXPECT_EQ(files(), before);
    }
}
#endif

// A document can be made from a file which is none: that file is only read
TEST_F(SaveTargetsGtkTest, aPictureOrTemplateIsNeverTheFileOfTheDocument) {
    control->getScheduler()->start();
    for (const char* name: {"photo.png", "SCAN.PNG", "mine.xopt", "OTHER.XOPT"}) {
        SCOPED_TRACE(name);
        const fs::path source = dir / name;
        if (source.extension() == ".png" || source.extension() == ".PNG") {
            writePicture(source);
        } else {
            std::ofstream(source) << "xoj/template\ncopyLastPageSettings=true\nsize=300x200\nbackgroundType=lined\n";
        }
        const std::string before = bytesOf(source);
        const size_t files = filesInFolder();

        open(source);
        EXPECT_TRUE(documentPath().empty()) << documentPath();
        ASSERT_EQ(control->getDocument()->getPageCount(), 1U);
        EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
        EXPECT_EQ(nameAskedForBySave(), source.stem().string() + ".xopp");
        EXPECT_EQ(bytesOf(source), before);

        control->getPageBackgroundChangeController()->insertNewPage(1);
        autosave();
        EXPECT_EQ(filesInFolder(), files) << "the autosave of an untitled document is in the cache folder";
        EXPECT_EQ(nameAskedForBySave(), source.stem().string() + ".xopp");
        control->getDocumentCloser().close([](bool) {}, true, true, true);
        runMainLoop();
        EXPECT_EQ(bytesOf(source), before);
        EXPECT_EQ(filesInFolder(), files);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    }
}

TEST_F(SaveTargetsGtkTest, aNotebookMadeFromAPictureOpensWithIt) {
    control->getScheduler()->start();
    const fs::path photo = dir / "photo.png";
    const fs::path notebook = dir / "photo.xopp";
    writePicture(photo);
    const std::string before = bytesOf(photo);
    open(photo);
    ASSERT_TRUE(saveTo(notebook));
    EXPECT_EQ(documentPath(), notebook);
    ASSERT_TRUE(saveTo(std::nullopt)) << "now it has a file of its own";
    EXPECT_EQ(bytesOf(photo), before);

    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    open(notebook);
    Document* doc = control->getDocument();
    doc->lock_shared();
    PageRef page = doc->getPage(0);
    EXPECT_TRUE(page->getBackgroundType().isImagePage());
    EXPECT_NE(page->getBackgroundImage().getPixbuf(), nullptr);
    EXPECT_EQ(page->getWidth(), 120);
    EXPECT_EQ(page->getHeight(), 80);
    doc->unlock_shared();
}

TEST_F(SaveTargetsGtkTest, savingAsThePictureInTheBackgroundIsRefused) {
    control->getScheduler()->start();
    const fs::path photo = dir / "photo.png";
    writePicture(photo);
    const std::string before = bytesOf(photo);
    open(photo);
    EXPECT_FALSE(saveTo(photo));
    EXPECT_EQ(bytesOf(photo), before);
    EXPECT_TRUE(documentPath().empty());
    EXPECT_EQ(filesInFolder(), 1U);
}

// Whatever the way the path got into the document, or the file to the path
TEST_F(SaveTargetsGtkTest, aFileWhichIsNoNotebookIsNotReplacedUnasked) {
    control->getScheduler()->start();
    const fs::path own = dir / "own.xopp";
    writeNotebook(own, 1);
    open(own);
    for (const char* content: {"%PDF-1.7 something else", "PK\x03\x04 an archive, or not", "plain text"}) {
        SCOPED_TRACE(content);
        std::ofstream(own, std::ios::binary) << content;
        EXPECT_FALSE(saveTo(std::nullopt));
        EXPECT_EQ(bytesOf(own), content);
        EXPECT_EQ(filesInFolder(), 1U);
        EXPECT_EQ(documentPath(), own);
    }
    // The user has chosen that very name, and was asked about it
    EXPECT_TRUE(saveTo(own));
    EXPECT_TRUE(saveTo(std::nullopt));

    // Nothing can be lost in an empty file, or one which is gone
    std::ofstream(own, std::ios::binary | std::ios::trunc).close();
    EXPECT_TRUE(saveTo(std::nullopt));
    fs::remove(own);
    EXPECT_TRUE(saveTo(std::nullopt));
}

TEST_F(SaveTargetsGtkTest, aNotebookWithAnotherExtensionIsStillSavedInPlace) {
    control->getScheduler()->start();
    for (const char* name: {"notes.bak", "notes.XOPP", "notes"}) {
        SCOPED_TRACE(name);
        const fs::path own = dir / name;
        writeNotebook(own, 2);
        open(own);
        EXPECT_EQ(documentPath(), own);
        EXPECT_TRUE(saveTo(std::nullopt));
    }
}

}  // namespace
