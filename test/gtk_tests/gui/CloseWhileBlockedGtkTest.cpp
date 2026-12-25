/*
 * Xournal++
 *
 * Closing and quitting while a blocking job (save, export) runs: the document is closed once, after the job.
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <chrono>
#include <fstream>
#include <future>
#include <memory>
#include <shared_mutex>
#include <string>
#include <thread>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../DocumentEdit.h"
#include "control/Control.h"
#include "control/jobs/BlockingJob.h"
#include "control/jobs/PdfExportJob.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "model/Document.h"
#include "model/Layer.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfDocument.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/raii/GObjectSPtr.h"

#include "filesystem.h"

namespace {

constexpr size_t PAGES = 4;

/// A blocking job that ends when the test says so. It notes how many pages the document had then.
class HeldJob: public BlockingJob {
public:
    HeldJob(Control* control, std::shared_future<void> release, std::atomic<size_t>& pagesSeen):
            BlockingJob(control, "Held"), release(std::move(release)), pagesSeen(pagesSeen) {}

protected:
    void run() override {
        release.wait();
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        pagesSeen = doc->getPageCount();
    }

private:
    std::shared_future<void> release;
    std::atomic<size_t>& pagesSeen;
};

class CloseWhileBlockedGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");
        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.CloseWhileBlockedTest.t" + std::to_string(++appCounter);
        app = gtk_application_new(appId.c_str(), G_APPLICATION_NON_UNIQUE);
        ASSERT_TRUE(g_application_register(G_APPLICATION(app), nullptr, nullptr));
        control = std::make_unique<Control>(G_APPLICATION(app), &paths);
        control->getSettings()->setAutosaveEnabled(false);
        window = std::make_unique<MainWindow>(&paths, control.get(), app);
        control->initWindow(window.get(), true);
        window->populate(&paths);
        control->openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        window->show(nullptr);
        control->getScheduler()->start();
        for (size_t i = 1; i < PAGES; ++i) {
            control->insertPage(std::make_shared<XojPage>(595, 842), i, false);
        }
        control->getUndoRedoHandler()->clearContents();
        pump();
        ASSERT_EQ(control->getDocument()->getPageCount(), PAGES);
    }

    void TearDown() override {
        if (control) {
            released();
            control->getScheduler()->stop();
            pump();
        }
        if (window) {
            gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
            gtk_widget_set_visible(window->getWindow(), false);
            pump();
        }
        window.reset();
        control.reset();
        g_clear_object(&app);
        pump();
    }

    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }

    template <class Condition>
    bool waitFor(const Condition& condition) {
        const gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (!condition()) {
            if (g_get_monotonic_time() > end) {
                return false;
            }
            pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return true;
    }

    size_t pageCount() {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        return doc->getPageCount();
    }

    /// Waits for the document to be closed. A page put into the closed document then stays unless it is closed again.
    void expectClosedOnce() {
        ASSERT_TRUE(waitFor([&] { return pageCount() == 0; })) << "the request was forgotten";
        Document* doc = control->getDocument();
        doc->lock();
        doc->addPage(std::make_shared<XojPage>(595, 842));
        doc->unlock();
        for (int i = 0; i < 20; ++i) {
            pump();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        EXPECT_EQ(pageCount(), 1U) << "closed a second time";
    }

    void startHeldJob() {
        auto* job = new HeldJob(control.get(), release.get_future().share(), pagesSeen);
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    }

    void released() {
        if (!isReleased) {
            isReleased = true;
            release.set_value();
        }
    }

    /// Releases the job a little later: should a close request wait for it on this thread, it does not hang
    std::thread releaseSoon() {
        return std::thread([this] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            released();
        });
    }

    void modifyDocument() {
        PageRef page = control->getDocument()->getPage(0);
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(1);
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(20, 20));
        Stroke* s = stroke.get();
        Layer* layer = page->getSelectedLayer();
        xoj::test::editDocument(*control, [&] { layer->addElement(std::move(stroke)); });
        control->getUndoRedoHandler()->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, s));
    }

    /// The "save before closing?" dialogs on screen
    static std::vector<AdwMessageDialog*> questions() {
        std::vector<AdwMessageDialog*> found;
        GList* list = gtk_window_list_toplevels();
        for (GList* l = list; l; l = l->next) {
            if (ADW_IS_MESSAGE_DIALOG(l->data) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
                found.push_back(ADW_MESSAGE_DIALOG(l->data));
            }
        }
        g_list_free(list);
        return found;
    }

    /// Answers the only question (1: save, 2: discard, 3: cancel)
    void answer(const char* response) {
        ASSERT_EQ(questions().size(), 1U);
        const xoj::util::GObjectSPtr<AdwMessageDialog> dialog(questions().front(), xoj::util::ref);
        adw_message_dialog_response(dialog.get(), response);  // May close it already
        gtk_window_destroy(GTK_WINDOW(dialog.get()));
        pump();
    }

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    std::promise<void> release;
    bool isReleased = false;
    std::atomic<size_t> pagesSeen = 0;
};

TEST_F(CloseWhileBlockedGtkTest, QuitWaitsForTheJobAndClosesOnce) {
    startHeldJob();
    std::thread later = releaseSoon();
    control->quit();
    control->quit();
    control->quit();
    later.join();

    expectClosedOnce();
    EXPECT_EQ(pagesSeen, PAGES) << "the document was closed under the job";
}

TEST_F(CloseWhileBlockedGtkTest, AnExportSkipsNoPageWhenQuittingDuringIt) {
    const fs::path out = fs::temp_directory_path() / "xopp-quit-during-export.pdf";
    fs::remove(out);
    auto* job = new PdfExportJob(control.get(), out);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    control->quit();

    ASSERT_TRUE(waitFor([&] { return pageCount() == 0; }));
    XojPdfDocument pdf;
    GError* error = nullptr;
    ASSERT_TRUE(pdf.load(out, "", &error));
    EXPECT_EQ(pdf.getPageCount(), PAGES);
    fs::remove(out);
}

TEST_F(CloseWhileBlockedGtkTest, AFailedExportKeepsTheWindowForItsMessage) {
    auto* job = new PdfExportJob(control.get(), fs::temp_directory_path() / "xopp-no-such-folder" / "out.pdf");
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    control->quit();

    ASSERT_TRUE(waitFor([] { return !questions().empty(); })) << "no message";
    for (int i = 0; i < 20; ++i) {
        pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(pageCount(), PAGES) << "closed behind the message";
    gtk_window_destroy(GTK_WINDOW(questions().front()));
    pump();

    control->quit();
    expectClosedOnce();
}

TEST_F(CloseWhileBlockedGtkTest, TheSaveQuestionComesOnceAfterTheJob) {
    modifyDocument();
    startHeldJob();
    std::thread later = releaseSoon();
    control->quit();
    control->quit();
    EXPECT_TRUE(questions().empty()) << "asked while the job runs";
    later.join();

    ASSERT_TRUE(waitFor([] { return !questions().empty(); }));
    control->quit();
    pump();
    EXPECT_EQ(pageCount(), PAGES);
    answer("2");
    expectClosedOnce();
    EXPECT_EQ(pagesSeen, PAGES);
}

TEST_F(CloseWhileBlockedGtkTest, AfterCancelTheNextRequestAsksAgain) {
    modifyDocument();
    startHeldJob();
    control->quit();
    released();
    ASSERT_TRUE(waitFor([] { return !questions().empty(); }));
    answer("3");
    EXPECT_EQ(pageCount(), PAGES);

    control->quit();
    pump();
    answer("2");
    expectClosedOnce();
}

TEST_F(CloseWhileBlockedGtkTest, SavingBeforeClosingWithRequestsMeanwhile) {
    const fs::path file = fs::temp_directory_path() / "xopp-close-after-save.xopp";
    fs::remove(file);
    control->getDocument()->setFilepath(file);
    modifyDocument();
    { std::ofstream(file) << "<xournal/>"; }
    control->quit();
    pump();
    answer("1");  // the save is a blocking job as well
    control->quit();

    expectClosedOnce();
    EXPECT_GT(fs::file_size(file), std::string("<xournal/>").size());
    fs::remove(file);
    fs::remove(fs::path(file) += "~");
}

}  // namespace
