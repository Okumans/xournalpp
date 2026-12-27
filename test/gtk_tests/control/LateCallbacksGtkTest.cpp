/*
 * Xournal++
 *
 * What comes back late: answers to dialogs whose owner is gone, the end of a blocking job while another runs, and
 * changes of the pages while a background job runs
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/jobs/AutosaveJob.h"
#include "control/jobs/BlockingJob.h"
#include "control/settings/ThemePreset.h"
#include "control/tools/LinkHandler.h"
#include "gui/dialog/SettingsDialog.h"
#include "model/DocumentWrite.h"
#include "model/Link.h"
#include "model/LinkTarget.h"

#include "ToolFixture.h"

using namespace std::chrono_literals;

namespace {

GtkWidget* find(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* child = gtk_widget_get_first_child(root); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* found = find(child, matches)) {
            return found;
        }
    }
    return nullptr;
}

/// A widget of any window
GtkWidget* findInWindows(const std::function<bool(GtkWidget*)>& matches) {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); ++i) {
        auto* window = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(window);
        if (GtkWidget* found = find(window, matches)) {
            return found;
        }
    }
    return nullptr;
}

class NothingJob final: public BlockingJob {
public:
    explicit NothingJob(Control* control, const std::string& name = "Test"): BlockingJob(control, name) {}

protected:
    ~NothingJob() override = default;
    void run() override {}
};

/// A background job which stays in run() until released, and tells whether it gave up waiting instead
struct HeldState {
    std::promise<void> reached;
    std::promise<void> release;
    std::atomic<bool> gaveUp{false};
};

class HeldJob final: public Job {
public:
    explicit HeldJob(HeldState& state): state(state) {}
    JobType getType() override { return JOB_TYPE_AUTOSAVE; }

protected:
    ~HeldJob() override = default;
    void run() override {
        state.reached.set_value();
        state.gaveUp = state.release.get_future().wait_for(10s) == std::future_status::timeout;
    }

private:
    HeldState& state;
};

/// Ends like a job which asks for its afterRun(), and tells whether it got it
class AnsweringJob final: public BlockingJob {
public:
    AnsweringJob(Control* control, std::shared_ptr<int> answers):
            BlockingJob(control, "Test"), answers(std::move(answers)) {}

protected:
    ~AnsweringJob() override = default;
    void run() override { callAfterRun(); }
    void afterRun() override { ++*answers; }

private:
    std::shared_ptr<int> answers;  ///< may answer after the test has ended
};

class NotingAutosaveJob final: public AutosaveJob {
public:
    NotingAutosaveJob(Autosave& autosave, std::shared_ptr<int> answers):
            AutosaveJob(autosave), answers(std::move(answers)) {}
    void afterRun() override { ++*answers; }

private:
    std::shared_ptr<int> answers;
};

/// Holds the thread which logs "Autosaving to ...": an autosave which is running, before it writes
struct HeldAutosave {
    static inline std::promise<void>* reached = nullptr;
    static inline std::shared_future<void> released;

    static void log(const gchar* domain, GLogLevelFlags level, const gchar* message, gpointer data) {
        g_log_default_handler(domain, level, message, data);
        if (reached && message && std::string(message).starts_with("Autosaving to")) {
            std::exchange(reached, nullptr)->set_value();
            released.wait_for(10s);
        }
    }
};

class LateCallbacksGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
    }
    void TearDown() override {
        // Also after a test which destroyed the control itself
        if (app) {
            tearDown();
        }
    }

    bool progressShown() { return gtk_widget_get_visible(window->get("statusbar")); }
};

TEST_F(LateCallbacksGtk, theWindowStaysBlockedUntilTheLastBlockingJobIsDone) {
    auto* first = new NothingJob(control.get());
    auto* second = new NothingJob(control.get());
    const auto closed = std::make_shared<int>(0);  // for a late callback

    first->execute();
    first->unref();
    pump();
    EXPECT_TRUE(progressShown()) << "the second job has not run yet";
    control->getDocumentCloser().close([closed](bool) { ++*closed; });
    pump();
    EXPECT_EQ(*closed, 0) << "closing waits for every job";

    second->execute();
    second->unref();
    pump();
    EXPECT_FALSE(progressShown());
    EXPECT_EQ(*closed, 1);
}

TEST_F(LateCallbacksGtk, theStatusBarNamesAJobWhichStillRuns) {
    auto* first = new NothingJob(control.get(), "First");
    auto* second = new NothingJob(control.get(), "Second");
    auto shown = [this] { return std::string(gtk_label_get_text(GTK_LABEL(window->get("lbState")))); };
    EXPECT_EQ(shown(), "First");

    first->execute();
    first->unref();
    pump();
    EXPECT_EQ(shown(), "Second");

    second->execute();
    second->unref();
    pump();
    EXPECT_FALSE(progressShown());
}

TEST_F(LateCallbacksGtk, theStatusBarKeepsTheNameOfTheJobWhichIsLeft) {
    auto* first = new NothingJob(control.get(), "First");
    auto* second = new NothingJob(control.get(), "Second");

    // The priorities of the scheduler: the later job may run first
    second->execute();
    second->unref();
    pump();
    EXPECT_EQ(std::string(gtk_label_get_text(GTK_LABEL(window->get("lbState")))), "First");

    first->execute();
    first->unref();
    pump();
}

TEST_F(LateCallbacksGtk, aJobAnswersWhileItsControlLives) {
    const auto answers = std::make_shared<int>(0);
    auto* job = new AnsweringJob(control.get(), answers);
    job->execute();
    job->unref();
    pump();
    EXPECT_EQ(*answers, 1);
}

TEST_F(LateCallbacksGtk, aJobWhoseControlIsGoneIsNotAskedToFinish) {
    const auto answers = std::make_shared<int>(0);
    auto* blocking = new AnsweringJob(control.get(), answers);
    blocking->execute();
    blocking->unref();
    auto* autosave = new NotingAutosaveJob(control->getAutosave(), answers);
    autosave->execute();
    autosave->unref();

    // The window goes first, then the control: what the jobs have posted is still waiting
    window.reset();
    control->getScheduler()->stop();
    control.reset();
    pump();
    EXPECT_EQ(*answers, 0);
}

/// The control is destroyed while an autosave runs: it must not write the file again after it was deleted
TEST_F(LateCallbacksGtk, anAutosaveRunningAtShutdownLeavesNoFile) {
    const fs::path dir = fs::temp_directory_path() / "xopp-shutdown-autosave";
    fs::remove_all(dir);
    fs::create_directories(dir);
    control->getDocument()->setFilepath(dir / "doc.xopp");
    // The last autosave: the control deletes it, which tells when it is past that step
    const fs::path previous = dir / "previous.autosave.xopp";
    std::ofstream(previous) << "old";
    control->getAutosave().setLastAutosaveFile({previous, dir / "previous.xopp"},
                                               control->getDocument()->getContentId());

    std::promise<void> reached;
    std::promise<void> release;
    HeldAutosave::reached = &reached;
    HeldAutosave::released = release.get_future().share();
    auto* oldHandler = g_log_set_default_handler(HeldAutosave::log, nullptr);
    // Its afterRun() leaves the control alone: only the file matters here
    const auto answers = std::make_shared<int>(0);
    auto* autosave = new NotingAutosaveJob(control->getAutosave(), answers);
    control->getScheduler()->addJob(autosave, JOB_PRIORITY_NONE);
    autosave->unref();
    reached.get_future().wait();

    std::thread releaser([&] {
        // As long as the control waits for the job first, the file stays: then the wait ends
        for (int i = 0; i < 50 && fs::exists(previous); ++i) {
            std::this_thread::sleep_for(10ms);
        }
        release.set_value();
    });
    window.reset();
    control.reset();
    releaser.join();
    g_log_set_default_handler(oldHandler, nullptr);

    EXPECT_FALSE(fs::exists(dir / ".doc.autosave.xopp"));
    EXPECT_FALSE(fs::exists(previous));
    pump();
    fs::remove_all(dir);
}

TEST_F(LateCallbacksGtk, pagesChangeWhileABackgroundJobRuns) {
    HeldState state;
    auto* job = new HeldJob(state);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    state.reached.get_future().wait();

    Document* doc = control->getDocument();
    doc->insertPage(DocumentWrite(*doc), std::make_shared<XojPage>(595, 842), 1);
    control->firePageInserted(1, doc->getPage(1));
    doc->movePage(DocumentWrite(*doc), 1, 0);
    control->firePageMoved(1, 0);
    doc->deletePage(DocumentWrite(*doc), 0);
    control->firePageDeleted(0);
    control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);

    state.release.set_value();
    control->getScheduler()->stop();
    EXPECT_FALSE(state.gaveUp) << "the pages were only changed once the job had ended";
    control->getScheduler()->start();
    pump();
}

/// The job notes its file from the worker while the main thread removes the last one. A race here shows only to
/// ThreadSanitizer
TEST_F(LateCallbacksGtk, theLastAutosaveIsDeletedWhileTheNextIsWritten) {
    for (int i = 0; i < 20; ++i) {
        auto* autosave = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(autosave, JOB_PRIORITY_NONE);
        autosave->unref();
    }
    HeldState state;
    auto* last = new HeldJob(state);
    control->getScheduler()->addJob(last, JOB_PRIORITY_NONE);
    last->unref();

    auto reached = state.reached.get_future();
    while (reached.wait_for(1ms) != std::future_status::ready) {
        control->getAutosave().deleteLastAutosaveFile();
    }
    state.release.set_value();
    control->getScheduler()->stop();
    control->getScheduler()->start();
    control->getAutosave().deleteLastAutosaveFile();
    pump();
}

TEST_F(LateCallbacksGtk, aLinkEditedAfterItsPageViewIsGoneIsLeftAlone) {
    auto link = std::make_unique<Link>();
    link->setText("old");
    link->setLink(std::make_shared<UrlTarget>("https://example.invalid/old"));
    link->move(100, 100);
    const Link* added = link.get();
    edit([&](const DocumentWrite& write) { page->getSelectedLayer()->addElement(write, std::move(link)); });
    const auto box = added->getBoundingBox();

    auto handler = std::make_unique<LinkHandler>(xournal);
    handler->startEditing(page, static_cast<int>(box.x + box.width / 2), static_cast<int>(box.y + box.height / 2));
    pump();
    GtkWidget* ok = findInWindows([](GtkWidget* w) {
        const char* id = GTK_IS_BUILDABLE(w) ? gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)) : nullptr;
        return id && std::string(id) == "btOk";
    });
    ASSERT_NE(ok, nullptr);

    handler.reset();
    g_signal_emit_by_name(ok, "clicked");
    pump();
    ASSERT_EQ(page->getSelectedLayer()->getElementsView().size(), 1U);
    EXPECT_EQ(*page->getSelectedLayer()->getElementsView().begin(), added);
}

}  // namespace
