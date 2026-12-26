/*
 * Xournal++
 *
 * The questions about the work which a killed or crashed program left behind
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <utility>

#include <adwaita.h>
#include <config-test.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zlib.h>

#include "control/AutosaveRecord.h"
#include "control/Control.h"
#include "control/CrashHandler.h"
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
#include "model/Layer.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "undo/InsertUndoAction.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"

#include "filesystem.h"

using namespace std::chrono_literals;

namespace {

void runMainLoop(int milliseconds = 150) {
    const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
    const guint wakeUp = g_timeout_add(10, +[](gpointer) -> gboolean { return G_SOURCE_CONTINUE; }, nullptr);
    while (g_get_monotonic_time() < end) {
        g_main_context_iteration(nullptr, true);
    }
    g_source_remove(wakeUp);
}

/// Runs the main loop until the condition holds, or for ten seconds: a loaded computer is slow, not wrong
template <class Condition>
bool runMainLoopUntil(Condition condition) {
    for (int i = 0; i < 1000 && !condition(); ++i) {
        runMainLoop(10);
    }
    return condition();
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

void writeNotebook(const fs::path& path, int strokes) {
    std::string xml = R"(<?xml version="1.0"?><xournal creator="t" fileversion="4"><page width="200" height="200">)"
                      R"(<background type="solid" color="#ffffffff" style="plain"/><layer>)";
    for (int i = 0; i < strokes; ++i) {
        xml += R"(<stroke tool="pen" color="#000000ff" width="1">1 1 20 20</stroke>)";
    }
    xml += "</layer></page></xournal>";
    gzFile f = gzopen(path.string().c_str(), "wb");
    ASSERT_NE(f, nullptr);
    gzwrite(f, xml.data(), static_cast<unsigned>(xml.size()));
    gzclose(f);
}

constexpr const char* DISCARD = "1";
constexpr const char* RESTORE = "2";
constexpr const char* DELETE_FILE = "1";      // of the emergency save
constexpr const char* RESTORE_FILE = "2";     // of the emergency save
constexpr const char* DISCARD_CHANGES = "2";  // "This document is not saved yet"
constexpr const char* CANCEL = "3";           // "This document is not saved yet"

class WorkRecoveryGtk: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_work_recovery";
        fs::remove_all(dir);
        fs::create_directories(dir);
        records = Util::getStateSubfolder("autosaves");
        emergency = Util::getConfigFile("emergencysave.xopp");
        removeLeftovers();
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.WorkRecoveryGtk.t" + std::to_string(++appCounter);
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
        control->getScheduler()->start();
        runMainLoop();
    }

    void TearDown() override {
        if (control) {
            closeWindow();
        }
        if (app) {
            g_object_unref(app);
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
        removeLeftovers();
    }

    void closeWindow() {
        control->getScheduler()->stop();
        runMainLoop(30);
        while (GtkWindow* message = findMessage()) {
            gtk_window_destroy(message);
            runMainLoop(30);
        }
        window.reset();
        runMainLoop(30);
        control.reset();
    }

    void removeLeftovers() {
        std::error_code ec;
        fs::remove(emergency, ec);
        for (const auto& entry: fs::directory_iterator(records, ec)) {
            fs::remove(entry.path(), ec);
        }
    }

    AutosaveRecord::Work workOf(const std::string& name) const {
        return {dir / ("." + name + ".autosave.xopp"), dir / (name + ".xopp")};
    }

    /// As a program leaves it which was killed: the document has one stroke, its autosave two. @return the record's id
    std::string leaveBehind(const AutosaveRecord::Work& work, fs::file_time_type::duration age = 0s) {
        if (!work.document.empty()) {
            writeNotebook(work.document, 1);
            fs::last_write_time(work.document, fs::file_time_type::clock::now() - age - 1h);
        }
        writeNotebook(work.autosave, 2);
        fs::last_write_time(work.autosave, fs::file_time_type::clock::now() - age);
        AutosaveRecord record(records);
        EXPECT_TRUE(record.write(work));
        return record.getId();
    }

    void leaveEmergencySave(const std::string& recordId) {
        writeNotebook(emergency, 3);
        ASSERT_TRUE(g_file_set_contents(AutosaveRecord::emergencySaveNote(records).string().c_str(), recordId.c_str(),
                                        -1, nullptr));
    }

    /// What the next start would ask about
    size_t leftovers() const { return WorkRecovery::findAutosaves(AutosaveRecord::claimLeftovers(records)).size(); }

    void start() {
        control->getWorkRecovery().offerAll();
        runMainLoop(200);
    }

    static bool isAsked(const std::string& text) {
        return runMainLoopUntil([&] { return textOfMessage().find(text) != std::string::npos; });
    }
    static bool nothingIsAsked() {
        runMainLoop(300);
        return findMessage() == nullptr;
    }

    static void answer(const char* response) {
        GtkWindow* dialog = findMessage();
        ASSERT_NE(dialog, nullptr);
        adw_message_dialog_response(ADW_MESSAGE_DIALOG(dialog), response);
        runMainLoop(200);
    }
    static void closeQuestion() {  // What Escape does
        GtkWindow* dialog = findMessage();
        ASSERT_NE(dialog, nullptr);
        gtk_window_close(dialog);
        runMainLoop(200);
    }

    void open(const fs::path& file) {
        control->getDocumentOpener().openFile(file);
        runMainLoop(300);
    }

    void autosave() {
        auto* job = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        ASSERT_TRUE(runMainLoopUntil([&] { return !undoRedo().isChangedAutosave(); }));
        runMainLoop(50);
    }

    void save() {
        const auto saved = std::make_shared<std::optional<bool>>();  // for a late callback
        control->getDocumentSaver().save([saved](bool ok) { *saved = ok; });
        ASSERT_TRUE(runMainLoopUntil([&] { return saved->has_value(); }));
        ASSERT_TRUE(**saved);
    }

    size_t openStrokes() {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        return doc->getPage(0)->getSelectedLayer()->getElementsView().size();
    }

    fs::path documentPath() {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        return doc->getFilepath();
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

    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
    fs::path dir;
    fs::path records;
    fs::path emergency;
};

TEST_F(WorkRecoveryGtk, nothingLeftNothingAsked) {
    start();
    EXPECT_TRUE(nothingIsAsked()) << textOfMessage();
}

TEST_F(WorkRecoveryGtk, restoredWorkIsAnUnsavedDocumentWithItsOldPath) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    EXPECT_NE(textOfMessage().find("lecture.xopp"), std::string::npos) << textOfMessage();
    answer(RESTORE);

    EXPECT_EQ(openStrokes(), 2U);
    EXPECT_EQ(documentPath(), work.document);
    EXPECT_TRUE(undoRedo().isChanged());
    EXPECT_NE(std::string(gtk_window_get_title(control->getGtkWindow())).find("lecture"), std::string::npos);
    EXPECT_EQ(control->getSettings()->getLastSavePath(), dir);
    EXPECT_TRUE(fs::exists(work.autosave)) << "the work is nowhere else on disk";

    save();
    EXPECT_EQ(strokesIn(work.document), 2U);
    EXPECT_FALSE(undoRedo().isChanged());
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_EQ(leftovers(), 0U);
}

TEST_F(WorkRecoveryGtk, anUntitledDocumentStaysUntitled) {
    const AutosaveRecord::Work work{dir / "4711.autosave.xopp", {}};
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Untitled document"));
    answer(RESTORE);
    EXPECT_EQ(openStrokes(), 2U);
    EXPECT_TRUE(documentPath().empty());
    EXPECT_TRUE(undoRedo().isChanged());
}

TEST_F(WorkRecoveryGtk, laterAndEscapeAskAgainAtTheNextStart) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    closeQuestion();
    EXPECT_TRUE(nothingIsAsked());
    EXPECT_TRUE(fs::exists(work.autosave));
    EXPECT_EQ(leftovers(), 1U);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(std::to_string(GTK_RESPONSE_CANCEL).c_str());
    EXPECT_TRUE(fs::exists(work.autosave));
    EXPECT_EQ(leftovers(), 1U);
    EXPECT_EQ(openStrokes(), 0U);
}

TEST_F(WorkRecoveryGtk, discardDeletesTheAutosaveOnly) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(DISCARD);
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_EQ(strokesIn(work.document), 1U);
    EXPECT_EQ(leftovers(), 0U);
}

TEST_F(WorkRecoveryGtk, severalAreAskedAboutOneAfterTheOther) {
    leaveBehind(workOf("oldest"), 3h);
    leaveBehind(workOf("newest"), 1h);
    leaveBehind(workOf("middle"), 2h);
    start();
    ASSERT_TRUE(isAsked("Document: newest.xopp"));
    EXPECT_NE(textOfMessage().find("middle.xopp, oldest.xopp"), std::string::npos) << textOfMessage();
    answer(DISCARD);
    ASSERT_TRUE(isAsked("Document: middle.xopp"));
    answer(RESTORE);
    EXPECT_TRUE(nothingIsAsked()) << "the window holds one document";
    EXPECT_EQ(documentPath(), workOf("middle").document);
    EXPECT_EQ(leftovers(), 1U) << "the oldest one waits for the next start";
}

TEST_F(WorkRecoveryGtk, aDamagedAutosaveStaysAndTheNextIsAskedAbout) {
    const auto broken = workOf("broken");
    leaveBehind(broken);
    ASSERT_TRUE(g_file_set_contents(broken.autosave.string().c_str(), "no notebook", -1, nullptr));
    leaveBehind(workOf("good"), 1h);
    start();
    ASSERT_TRUE(isAsked("Document: broken.xopp"));
    answer(RESTORE);
    ASSERT_TRUE(isAsked("Document: good.xopp"));
    EXPECT_TRUE(fs::exists(broken.autosave));
    answer(DISCARD);
    EXPECT_TRUE(fs::exists(broken.autosave));
}

// --- what happens to the leftover once it is restored

TEST_F(WorkRecoveryGtk, aNewAutosaveReplacesTheLeftover) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(RESTORE);
    autosave();
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_EQ(strokesIn(dir / ".lecture.autosave-2.xopp"), 2U);
    EXPECT_EQ(leftovers(), 0U) << "it belongs to a running program";
    save();
    EXPECT_FALSE(fs::exists(dir / ".lecture.autosave-2.xopp"));
}

TEST_F(WorkRecoveryGtk, closingRestoredWorkAsksToSave) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(RESTORE);
    control->getDocumentCloser().close([](bool) {}, true);
    ASSERT_TRUE(isAsked("not saved yet"));
    answer(CANCEL);
    EXPECT_TRUE(fs::exists(work.autosave));
    control->getDocumentCloser().close([](bool) {}, true);
    ASSERT_TRUE(isAsked("not saved yet"));
    answer(DISCARD_CHANGES);
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_EQ(leftovers(), 0U);
}

TEST_F(WorkRecoveryGtk, restoringAsksAboutTheOpenDocument) {
    const auto work = workOf("lecture");
    leaveBehind(work);
    draw();
    start();
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(RESTORE);
    ASSERT_TRUE(isAsked("not saved yet"));
    answer(CANCEL);
    EXPECT_EQ(openStrokes(), 1U);
    EXPECT_EQ(leftovers(), 1U);
}

// --- the emergency save

TEST_F(WorkRecoveryGtk, theEmergencySaveOfTheSameDocumentIsAskedAboutOnce) {
    const auto work = workOf("lecture");
    leaveEmergencySave(leaveBehind(work));
    start();
    ASSERT_TRUE(isAsked("Recovery file detected"));
    EXPECT_NE(textOfMessage().find("lecture.xopp"), std::string::npos) << textOfMessage();
    answer(RESTORE_FILE);
    EXPECT_TRUE(nothingIsAsked()) << textOfMessage();
    EXPECT_EQ(openStrokes(), 3U) << "the emergency save is newer";
    EXPECT_EQ(documentPath(), work.document);
    EXPECT_TRUE(fs::exists(emergency));
    EXPECT_TRUE(fs::exists(work.autosave));
    save();
    EXPECT_FALSE(fs::exists(emergency));
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_EQ(strokesIn(work.document), 3U);
}

TEST_F(WorkRecoveryGtk, deletingTheEmergencySaveDeletesTheOlderCopy) {
    const auto work = workOf("lecture");
    leaveEmergencySave(leaveBehind(work));
    leaveBehind(workOf("other"));
    start();
    ASSERT_TRUE(isAsked("Recovery file detected"));
    answer(DELETE_FILE);
    EXPECT_FALSE(fs::exists(emergency));
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_TRUE(isAsked("Document: other.xopp"));
}

TEST_F(WorkRecoveryGtk, theOlderCopyIsOfferedIfTheEmergencySaveIsDamaged) {
    const auto work = workOf("lecture");
    leaveEmergencySave(leaveBehind(work));
    ASSERT_TRUE(g_file_set_contents(emergency.string().c_str(), "no notebook", -1, nullptr));
    start();
    ASSERT_TRUE(isAsked("Recovery file detected"));
    answer(RESTORE_FILE);
    ASSERT_TRUE(isAsked("Restore autosaved work?"));
    answer(RESTORE);
    EXPECT_EQ(openStrokes(), 2U);
}

// --- opening a document

TEST_F(WorkRecoveryGtk, openingADocumentAsksAboutItsAutosave) {
    const auto work = workOf("lecture");
    start();
    leaveBehind(work);
    leaveBehind(workOf("other"));
    open(work.document);
    ASSERT_TRUE(isAsked("Document: lecture.xopp"));
    EXPECT_EQ(textOfMessage().find("other"), std::string::npos) << textOfMessage();
    EXPECT_EQ(openStrokes(), 1U);
    answer(RESTORE);
    EXPECT_EQ(openStrokes(), 2U);
    EXPECT_EQ(documentPath(), work.document);
    EXPECT_TRUE(nothingIsAsked()) << textOfMessage();
}

TEST_F(WorkRecoveryGtk, openingADocumentSavedSinceAsksNothing) {
    const auto work = workOf("lecture");
    start();
    leaveBehind(work, 1h);
    fs::last_write_time(work.document, fs::file_time_type::clock::now());
    open(work.document);
    EXPECT_TRUE(nothingIsAsked()) << textOfMessage();
    EXPECT_TRUE(fs::exists(work.autosave));
    start();
    ASSERT_TRUE(isAsked("has been saved since then"));
}

// --- a normal session leaves nothing, and touches nothing of others

TEST_F(WorkRecoveryGtk, theOwnAutosaveGoesWithSavingUndoingAndClosing) {
    const auto work = workOf("lecture");
    writeNotebook(work.document, 1);
    open(work.document);
    const auto hasAutosave = [&] { return fs::exists(work.autosave); };

    draw();
    autosave();
    EXPECT_TRUE(hasAutosave());
    save();
    EXPECT_FALSE(hasAutosave()) << "saved";

    draw();
    autosave();
    EXPECT_TRUE(hasAutosave());
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    EXPECT_FALSE(hasAutosave()) << "replaced";

    open(work.document);
    draw();
    autosave();
    EXPECT_TRUE(hasAutosave());
    control->getDocumentCloser().close([](bool) {}, true);
    answer(DISCARD_CHANGES);
    EXPECT_FALSE(hasAutosave()) << "discarded";
    EXPECT_TRUE(fs::is_empty(records));
}

TEST_F(WorkRecoveryGtk, anAutosaveWhichWasDeletedWhenSavingIsWrittenAgain) {
    const auto work = workOf("lecture");
    writeNotebook(work.document, 1);
    open(work.document);
    draw();
    autosave();
    undoRedo().undo();
    draw();
    save();
    undoRedo().undo();
    EXPECT_TRUE(undoRedo().isChangedAutosave());
}

TEST_F(WorkRecoveryGtk, anAutosaveOfAReplacedDocumentIsNotKept) {
    const auto work = workOf("lecture");
    writeNotebook(work.document, 1);
    open(work.document);
    draw();
    auto* job = new AutosaveJob(control->getAutosave());
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    runMainLoop(500);
    EXPECT_FALSE(fs::exists(work.autosave));
    EXPECT_TRUE(fs::is_empty(records));
}

TEST_F(WorkRecoveryGtk, theAutosaveOfARunningProgramIsLeftAlone) {
    const auto work = workOf("lecture");
    writeNotebook(work.document, 1);
    writeNotebook(work.autosave, 2);
    AutosaveRecord running(records);
    ASSERT_TRUE(running.write(work));
    start();
    open(work.document);
    EXPECT_TRUE(nothingIsAsked()) << textOfMessage();

    draw();
    draw();
    autosave();
    EXPECT_EQ(strokesIn(work.autosave), 2U);
    EXPECT_EQ(strokesIn(dir / ".lecture.autosave-2.xopp"), 3U);
    closeWindow();
    EXPECT_TRUE(fs::exists(work.autosave));
    EXPECT_FALSE(fs::exists(dir / ".lecture.autosave-2.xopp"));
    running.clear();
    EXPECT_TRUE(fs::is_empty(records));
}

}  // namespace
