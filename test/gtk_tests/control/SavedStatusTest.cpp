/*
 * Xournal++
 *
 * What counts as saved: saving, autosaving and restoring the emergency save while the document changes
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zlib.h>

#include "control/Control.h"
#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/Extras.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/Util.h"

#include "AnswerQuestion.h"
#include "DocumentEdit.h"
#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

/// Waits for the worker thread alone: the main loop does not run, so nothing is told yet that the job is over
bool waitForFile(const fs::path& path) {
    for (int i = 0; i < 1000 && !fs::exists(path); ++i) {
        g_usleep(10000);
    }
    g_usleep(100000);
    return fs::exists(path);
}

GtkWindow* findMessage() {
    GtkWindow* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = GTK_WINDOW(l->data);
        }
    }
    g_list_free(list);
    return found;
}

std::string textOfMessage() {
    GtkWindow* dialog = findMessage();
    if (!dialog) {
        return "";
    }
    auto* message = ADW_MESSAGE_DIALOG(dialog);
    const char* heading = adw_message_dialog_get_heading(message);
    const char* body = adw_message_dialog_get_body(message);
    return std::string(heading ? heading : "") + "\n" + (body ? body : "");
}

/// The response ids of the question "This document is not saved yet"
constexpr const char* SAVE = "1";
constexpr const char* DISCARD = "2";
constexpr const char* CANCEL = "3";

void answer(const char* response) {
    ASSERT_NO_FATAL_FAILURE(xoj::test::answerQuestion(findMessage(), response));
    runMainLoop(100);
}

size_t strokesIn(const fs::path& path) {
    std::string content;
    if (gzFile f = gzopen(path.string().c_str(), "rb")) {
        char buf[4096];
        for (int n; (n = gzread(f, buf, sizeof(buf))) > 0;) {
            content.append(buf, static_cast<size_t>(n));
        }
        gzclose(f);
    }
    size_t count = 0;
    for (size_t pos = content.find("<stroke "); pos != std::string::npos; pos = content.find("<stroke ", pos + 1)) {
        ++count;
    }
    return count;
}

class SavedStatusGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_saved_status";
        fs::remove_all(dir);
        fs::create_directories(dir);
        removeEmergencyFiles();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.SavedStatusGtkTest.t" + std::to_string(++appCounter);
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
        target = dir / "note.xopp";
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
            runMainLoop(30);
            while (GtkWindow* message = findMessage()) {
                gtk_window_destroy(message);
                runMainLoop(30);
            }
        }
        window.reset();
        runMainLoop(30);
        control.reset();
        if (app) {
            g_object_unref(app);
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
        removeEmergencyFiles();
    }

    static void removeEmergencyFiles() {
        std::error_code ec;
        for (const auto& entry: fs::directory_iterator(Util::getConfigFile("x").parent_path(), ec)) {
            if (entry.path().filename().string().starts_with("emergencysave")) {
                fs::remove(entry.path(), ec);
            }
        }
    }

    UndoRedoHandler& undoRedo() { return *control->getUndoRedoHandler(); }

    /// What a pen stroke does
    void draw() {
        const PageRef page = control->getDocument()->getPage(0);
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(50, 50));
        stroke->setWidth(1);
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page,
                                *page->getSelectedLayer(), std::move(stroke));
    }

    void setTarget(const fs::path& path) {
        Document* doc = control->getDocument();
        doc->lock();
        doc->setFilepath(path);
        doc->unlock();
    }

    /// Saves to the target and calls `meanwhile` after the file was written but before the program hears of it
    template <class Meanwhile>
    void saveAndMeanwhile(Meanwhile meanwhile) {
        setTarget(target);
        control->getScheduler()->start();
        const auto saved = std::make_shared<std::optional<bool>>();  // the callback may come after a failed test
        control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
        ASSERT_TRUE(waitForFile(target));
        meanwhile();
        ASSERT_TRUE(waitFor([&] { return saved->has_value(); }, 10));
        ASSERT_TRUE(**saved);
    }

    void autosave() {
        auto* job = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    fs::path dir;
    fs::path target;
};

TEST_F(SavedStatusGtkTest, whatWasSavedIsSaved) {
    draw();
    saveAndMeanwhile([] {});
    EXPECT_FALSE(undoRedo().isChanged());
}

TEST_F(SavedStatusGtkTest, aStrokeDrawnWhileSavingStaysUnsaved) {
    draw();
    saveAndMeanwhile([&] { draw(); });
    EXPECT_EQ(strokesIn(target), 1U);
    EXPECT_TRUE(undoRedo().isChanged()) << "the second stroke is not in the file";
    EXPECT_NE(std::string(gtk_window_get_title(control->getGtkWindow())).find('*'), std::string::npos);
}

TEST_F(SavedStatusGtkTest, undoWhileSavingLeavesTheSavedStateAhead) {
    draw();
    draw();
    saveAndMeanwhile([&] { undoRedo().undo(); });
    EXPECT_TRUE(undoRedo().isChanged()) << "the file has a stroke the document no longer has";
    undoRedo().redo();
    EXPECT_FALSE(undoRedo().isChanged());
}

TEST_F(SavedStatusGtkTest, closingAsksAgainIfTheDocumentChangedWhileSaving) {
    draw();
    setTarget(target);
    std::ofstream(target) << "<xournal/>";         // an older version, else the question offers "Save As"
    const auto closed = std::make_shared<int>(0);  // the question may be answered after a failed test
    control->getDocumentCloser().close([closed](bool ok) { *closed = ok ? 1 : -1; }, true);
    answer(SAVE);  // queues the save: the scheduler does not run yet
    control->getScheduler()->start();
    for (int i = 0; i < 1000 && strokesIn(target) == 0; ++i) {
        g_usleep(10000);  // without running the main loop, as in waitForFile()
    }
    ASSERT_EQ(strokesIn(target), 1U);
    g_usleep(100000);
    draw();
    ASSERT_TRUE(waitFor([&] { return *closed != 0 || findMessage(); }, 10));

    EXPECT_EQ(*closed, 0) << "closed although a stroke is not in the file";
    ASSERT_NE(findMessage(), nullptr) << "the user is asked again";
    EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElements().size(), 2U);

    answer(SAVE);
    ASSERT_TRUE(waitFor([&] { return *closed != 0; }, 10));
    EXPECT_EQ(*closed, 1);
    EXPECT_EQ(strokesIn(target), 2U);
}

TEST_F(SavedStatusGtkTest, aFailedAutosaveIsTriedAgain) {
    draw();
    setTarget(dir / "missing" / "note.xopp");
    control->getScheduler()->start();
    autosave();
    waitFor([] { return !textOfMessage().empty(); });
    EXPECT_NE(textOfMessage().find("autosaving"), std::string::npos) << textOfMessage();
    EXPECT_TRUE(undoRedo().isChangedAutosave());

    // The same failure again is not reported a second time
    gtk_window_destroy(findMessage());
    autosave();
    runMainLoop(500);  // No second message must appear: give the job and its report the time to
    EXPECT_EQ(findMessage(), nullptr) << textOfMessage();
    EXPECT_TRUE(undoRedo().isChangedAutosave());

    fs::create_directories(dir / "missing");
    autosave();
    waitFor([this] { return !undoRedo().isChangedAutosave(); });
    EXPECT_FALSE(undoRedo().isChangedAutosave());
}

class RestoredEmergencySaveGtkTest: public SavedStatusGtkTest {
protected:
    /// Writes an emergency save with one stroke, as the crash handler leaves it, and restores it
    void restore(const std::string& background = R"(<background type="solid" color="#ffffffff" style="plain"/>)") {
        emergency = Util::getConfigFile("emergencysave.xopp");
        const std::string xml = R"(<?xml version="1.0"?><xournal creator="t" fileversion="4">)"
                                R"(<page width="200" height="200">)" +
                                background +
                                R"(<layer><stroke tool="pen" color="#000000ff" width="1">1 1 20 20</stroke></layer>)"
                                R"(</page></xournal>)";
        gzFile f = gzopen(emergency.string().c_str(), "wb");
        ASSERT_NE(f, nullptr);
        gzwrite(f, xml.data(), static_cast<unsigned>(xml.size()));
        gzclose(f);

        const auto restored = std::make_shared<bool>(false);
        control->getWorkRecovery().restoreWork({{emergency}, {}, std::nullopt},
                                               [restored](RestoredWork*) { *restored = true; });
        ASSERT_TRUE(waitFor([restored] { return *restored; }));
        runMainLoop();
    }

    std::vector<fs::path> keptCopies() {
        std::vector<fs::path> copies;
        for (const auto& entry: fs::directory_iterator(emergency.parent_path())) {
            const auto name = entry.path().filename().string();
            if (name.starts_with("emergencysave") && name != "emergencysave.xopp") {
                copies.push_back(entry.path());
            }
        }
        return copies;
    }

    fs::path emergency;
};

TEST_F(RestoredEmergencySaveGtkTest, theFileStaysUntilTheDocumentIsSaved) {
    restore();
    EXPECT_TRUE(undoRedo().isChanged());
    EXPECT_TRUE(fs::exists(emergency)) << "the restored document is nowhere on disk";

    saveAndMeanwhile([] {});
    EXPECT_FALSE(fs::exists(emergency)) << "it would be offered again";
    EXPECT_EQ(strokesIn(target), 1U);
}

TEST_F(RestoredEmergencySaveGtkTest, aFailedSaveKeepsTheFile) {
    restore();
    setTarget(dir / "missing" / "note.xopp");
    control->getScheduler()->start();
    const auto called = std::make_shared<bool>(false);
    control->getDocumentSaver().save([called](bool) { *called = true; });
    ASSERT_TRUE(waitFor([&] { return *called; }, 10));
    runMainLoop(100);  // The file must stay: give a removal the time to happen
    EXPECT_TRUE(fs::exists(emergency));
}

TEST_F(RestoredEmergencySaveGtkTest, closingWithoutSavingDiscardsTheFile) {
    restore();
    control->getDocumentCloser().close([](bool) {}, true);
    answer(CANCEL);
    EXPECT_TRUE(fs::exists(emergency));
    control->getDocumentCloser().close([](bool) {}, true);
    answer(DISCARD);
    EXPECT_TRUE(waitFor([&] { return !fs::exists(emergency); }, 10));
}

TEST_F(RestoredEmergencySaveGtkTest, discardingBeforeAnotherDocumentIsOpenedDiscardsTheFile) {
    restore();
    // As "Open" does: the document is replaced only after the question
    control->getDocumentCloser().close([this](bool closed) {
        if (closed) {
            control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        }
    });
    answer(DISCARD);
    EXPECT_TRUE(waitFor([&] { return !fs::exists(emergency); }, 10));
}

TEST_F(RestoredEmergencySaveGtkTest, anotherDocumentLeavesTheFileAlone) {
    restore();
    // Nothing was asked, so nothing was discarded
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    draw();
    saveAndMeanwhile([] {});
    EXPECT_TRUE(fs::exists(emergency));
}

TEST_F(RestoredEmergencySaveGtkTest, savingOverTheEmergencyFileKeepsIt) {
    restore();
    target = emergency;
    fs::remove(emergency);
    saveAndMeanwhile([] {});
    EXPECT_TRUE(fs::exists(emergency));
}

TEST_F(RestoredEmergencySaveGtkTest, aCopyIsKeptIfLoadingHadErrors) {
    restore(R"(<background type="pixmap" domain="absolute" filename="/nonexistent/image.png"/>)");
    const auto copies = keptCopies();
    ASSERT_EQ(copies.size(), 1U);
    EXPECT_NE(textOfMessage().find(copies[0].filename().string()), std::string::npos) << textOfMessage();
    EXPECT_TRUE(fs::exists(emergency));
    gtk_window_destroy(findMessage());

    saveAndMeanwhile([] {});
    EXPECT_FALSE(fs::exists(emergency));
    EXPECT_TRUE(fs::exists(copies[0]));
}

TEST_F(SavedStatusGtkTest, savingSaysThatMoreUnknownDataIsThereThanCanBeReadAgain) {
    // As copies made by the user can gather it: loading keeps xoj::Extras::MAX_BYTES_PER_DOCUMENT and no more
    xoj::Extras::List list;
    list.emplace_back("x-much", std::string(xoj::Extras::MAX_BYTES_PER_DOCUMENT, 'a'));
    xoj::test::editDocument(*control, [&](const DocumentWrite& write) {
        control->getDocument()->setExtras(write, xoj::Extras(std::move(list)));
    });
    saveAndMeanwhile([] {});
    ASSERT_TRUE(waitFor([] { return findMessage() != nullptr; }, 10));
    EXPECT_NE(textOfMessage().find("unknown"), std::string::npos) << textOfMessage();
    EXPECT_TRUE(fs::exists(target)) << "the file is saved with all of it";
}

}  // namespace
