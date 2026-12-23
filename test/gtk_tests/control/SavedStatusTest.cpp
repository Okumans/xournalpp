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
#include <string>
#include <vector>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zlib.h>

#include "control/Control.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/InsertUndoAction.h"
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
    GtkWindow* dialog = findMessage();
    ASSERT_NE(dialog, nullptr);
    adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialog), response);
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
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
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
    }

    UndoRedoHandler& undoRedo() { return *control->getUndoRedoHandler(); }

    /// What a pen stroke does
    void draw() {
        Document* doc = control->getDocument();
        doc->lock();
        PageRef page = doc->getPage(0);
        Layer* layer = page->getSelectedLayer();
        auto stroke = std::make_unique<Stroke>();
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(50, 50));
        stroke->setWidth(1);
        Stroke* element = stroke.get();
        layer->addElement(std::move(stroke));
        doc->unlock();
        undoRedo().addUndoAction(std::make_unique<InsertUndoAction>(page, layer, element));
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
        bool saved = false;
        control->save([&saved](bool ok) { saved = ok; });
        ASSERT_TRUE(waitForFile(target));
        meanwhile();
        runMainLoop(300);
        ASSERT_TRUE(saved);
    }

    void autosaveAndWait() {
        auto* job = new AutosaveJob(control.get());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        runMainLoop(500);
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
    std::ofstream(target) << "an older version";  // else the question offers "Save As"
    int closed = 0;
    control->close([&closed](bool ok) { closed = ok ? 1 : -1; }, true);
    answer(SAVE);  // queues the save: the scheduler does not run yet
    control->getScheduler()->start();
    for (int i = 0; i < 1000 && strokesIn(target) == 0; ++i) {
        g_usleep(10000);  // without running the main loop, as in waitForFile()
    }
    ASSERT_EQ(strokesIn(target), 1U);
    g_usleep(100000);
    draw();
    runMainLoop(400);

    EXPECT_EQ(closed, 0) << "closed although a stroke is not in the file";
    ASSERT_NE(findMessage(), nullptr) << "the user is asked again";
    EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElements().size(), 2U);

    answer(SAVE);
    runMainLoop(500);
    EXPECT_EQ(closed, 1);
    EXPECT_EQ(strokesIn(target), 2U);
}

TEST_F(SavedStatusGtkTest, aFailedAutosaveIsTriedAgain) {
    draw();
    setTarget(dir / "missing" / "note.xopp");
    control->getScheduler()->start();
    autosaveAndWait();
    EXPECT_NE(textOfMessage().find("autosaving"), std::string::npos) << textOfMessage();
    EXPECT_TRUE(undoRedo().isChangedAutosave());

    // The same failure again is not reported a second time
    gtk_window_destroy(findMessage());
    autosaveAndWait();
    EXPECT_EQ(findMessage(), nullptr) << textOfMessage();
    EXPECT_TRUE(undoRedo().isChangedAutosave());

    fs::create_directories(dir / "missing");
    autosaveAndWait();
    EXPECT_FALSE(undoRedo().isChangedAutosave());
}

}  // namespace
