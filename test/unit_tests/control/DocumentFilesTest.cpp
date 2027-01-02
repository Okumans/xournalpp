/*
 * Xournal++
 *
 * The classes for the document's file, without a window: the user's answers are made up here
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentSaver.h"
#include "control/files/FileDialogs.h"
#include "control/files/WindowTitle.h"
#include "control/importformat/ImportFormat.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "undo/EmergencySaveRestore.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {

/// Notes what is asked and leaves it open: the test answers
class FakeDialogs final: public FileDialogs {
public:
    struct Question {
        std::string text;
        std::vector<std::string> labels;
        xoj::util::move_only_function<void(int)> callback;
    };

    void ask(const std::string& question, const std::string&, const std::vector<XojMsgBox::Button>& buttons,
             xoj::util::move_only_function<void(int)> callback, int) override {
        std::vector<std::string> labels;
        for (const auto& b: buttons) {
            labels.push_back(b.label);
        }
        questions.push_back({question, std::move(labels), std::move(callback)});
    }
    std::function<void()> askUntilClosed(const std::string& question, const std::string& details,
                                         const std::vector<XojMsgBox::Button>& buttons,
                                         xoj::util::move_only_function<void(int)> callback,
                                         int defaultResponse) override {
        ask(question, details, buttons, std::move(callback), defaultResponse);
        return [this, n = ++lastNumber] {
            closed.push_back(n);
            questions.clear();
        };
    }
    void showError(const std::string& message) override { errors.push_back(message); }
    void showMarkup(const std::string& message, GtkMessageType) override { errors.push_back(message); }
    void chooseFileToOpen(const std::vector<xoj::importing::ImportFileType>&, std::function<void(fs::path)>) override {}
    void choosePdf(std::function<void(fs::path, bool)>) override {}
    void chooseWhereToSave(fs::path suggestedPath,
                           xoj::util::move_only_function<void(std::optional<fs::path>)> callback) override {
        suggested = std::move(suggestedPath);
        chooser = std::move(callback);
    }

    void answer(int response) {
        ASSERT_FALSE(questions.empty());
        Question q = std::move(questions.front());
        questions.erase(questions.begin());
        q.callback(response);
    }

    std::vector<Question> questions;
    int lastNumber = 0;
    std::vector<int> closed;  ///< The questions which the program took away
    std::vector<std::string> errors;
    fs::path suggested;
    xoj::util::move_only_function<void(std::optional<fs::path>)> chooser;
};

enum Answer { SAVE = 1, DISCARD, CANCEL };

class DocumentFilesTest: public ::testing::Test {
protected:
    struct Job {
        std::function<void(bool)> callback;
        std::optional<fs::path> saveAs;
    };

    void SetUp() override {
        gchar* tmp = g_dir_make_tmp("xopp-document-files-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100, 100));

        settings = std::make_unique<Settings>(dir / "settings.xml");
        settings->setLastSavePath(dir);
        autosave = std::make_unique<Autosave>(
                doc, undoRedo, *settings, scheduler, dialogs, [] { return false; }, dir / "records");
        saver = std::make_unique<DocumentSaver>(
                doc, undoRedo, *settings, *autosave, dialogs,
                DocumentSaver::Host{[this] { log += "end "; },
                                    [this](std::function<void(bool)> cb, std::optional<fs::path> saveAs, uint64_t) {
                                        jobs.push_back({std::move(cb), std::move(saveAs)});
                                    },
                                    [this] { log += "saved "; }, [this](const fs::path& file) { recent = file; },
                                    [this] { log += "title "; }});
        closer = std::make_unique<DocumentCloser>(
                doc, undoRedo, *saver, *autosave, dialogs,
                DocumentCloser::Host{[this] { return blocked; }, [this] { log += "end "; }, [this] { log += "leave "; },
                                     [this] { log += "before "; }, [this] { log += "after "; },
                                     [this](auto...) { ++askedWhileBlocked; }, [this] { ++toldThatNobodyWaits; }});
    }
    void TearDown() override {
        closer.reset();
        saver.reset();
        autosave.reset();
        settings.reset();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void change() { undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>()); }
    /// What SaveJob does at its end
    void finishJob(bool ok) {
        ASSERT_FALSE(jobs.empty());
        Job job = std::move(jobs.front());
        jobs.erase(jobs.begin());
        if (ok) {
            saver->resetSavedStatus(undoRedo.captureState());
        }
        job.callback(ok);
    }
    void close(bool allowDestroy = true, bool allowCancel = true) {
        closed.reset();
        closer->close([this](bool ok) { closed = ok; }, allowDestroy, allowCancel);
    }
    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }

    fs::path dir;
    DocumentHandler handler;
    Document doc{&handler};
    UndoRedoHandler undoRedo{doc, nullptr};
    XournalScheduler scheduler;
    FakeDialogs dialogs;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<Autosave> autosave;
    std::unique_ptr<DocumentSaver> saver;
    std::unique_ptr<DocumentCloser> closer;
    std::vector<Job> jobs;
    std::string log;
    fs::path recent;  ///< The last file added to the list
    bool blocked = false;
    int askedWhileBlocked = 0;
    int toldThatNobodyWaits = 0;
    std::optional<bool> closed;
};

TEST_F(DocumentFilesTest, anUnchangedDocumentIsClosedUnasked) {
    close();
    EXPECT_EQ(closed, true);
    EXPECT_TRUE(dialogs.questions.empty());
    EXPECT_EQ(doc.getPageCount(), 0U);
    EXPECT_EQ(log, "end leave before after ");
}

TEST_F(DocumentFilesTest, eachAnswerToTheSaveQuestion) {
    change();
    close();
    ASSERT_EQ(dialogs.questions.size(), 1U);
    EXPECT_EQ(dialogs.questions.front().labels.size(), 3U);
    dialogs.answer(CANCEL);
    EXPECT_EQ(closed, false);
    EXPECT_EQ(doc.getPageCount(), 1U);

    doc.setFilepath(dir / "gone.xopp");
    close(true, false);
    EXPECT_EQ(dialogs.questions.front().labels.size(), 2U) << "no Cancel";
    EXPECT_EQ(dialogs.questions.front().text, "Document file was removed.");
    dialogs.answer(DISCARD);
    EXPECT_EQ(closed, true);
    EXPECT_EQ(doc.getPageCount(), 0U);
    EXPECT_TRUE(jobs.empty());
}

TEST_F(DocumentFilesTest, savingBeforeClosingAsksAgainIfSomethingChangedMeanwhile) {
    std::ofstream(dir / "own.xopp") << "old";
    doc.setFilepath(dir / "own.xopp");
    change();
    close();
    dialogs.answer(SAVE);
    ASSERT_EQ(jobs.size(), 1U);
    EXPECT_FALSE(jobs.front().saveAs);
    EXPECT_FALSE(closed);
    saver->resetSavedStatus(undoRedo.captureState());
    EXPECT_EQ(recent, dir / "own.xopp");
    change();
    auto job = std::move(jobs.front());
    jobs.clear();
    job.callback(true);
    pump();
    EXPECT_FALSE(closed);
    ASSERT_EQ(dialogs.questions.size(), 1U);

    dialogs.answer(SAVE);
    finishJob(false);
    EXPECT_EQ(closed, false) << "the save failed";
    EXPECT_EQ(doc.getPageCount(), 1U);

    close();
    dialogs.answer(SAVE);
    finishJob(true);
    pump();
    EXPECT_EQ(closed, true);
    EXPECT_EQ(doc.getPageCount(), 0U);
}

TEST_F(DocumentFilesTest, aNewerCloseTakesTheQuestionOfTheOlderOne) {
    change();
    std::optional<bool> first;
    closer->close([&first](bool ok) { first = ok; }, true);
    close();
    EXPECT_EQ(dialogs.closed, std::vector{1});
    ASSERT_EQ(dialogs.questions.size(), 1U);
    EXPECT_FALSE(first) << "only from the main loop: the newer one is not done yet";
    pump();
    EXPECT_EQ(first, false);
    EXPECT_FALSE(closed);
    dialogs.answer(DISCARD);
    EXPECT_EQ(closed, true);

    // The system does not wait for this one
    doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100, 100));
    change();
    first.reset();
    closer->close([&first](bool ok) { first = ok; }, true, false);
    close();
    EXPECT_EQ(closed, false);
    EXPECT_EQ(dialogs.questions.size(), 1U);
    dialogs.answer(DISCARD);
    EXPECT_EQ(first, true);
}

TEST_F(DocumentFilesTest, anAnswerCountsOnlyForTheDocumentItWasAskedAbout) {
    const auto replaceDocument = [this] {
        Document other(&handler);
        other.addPage(xoj::test::writeTo(other), std::make_shared<XojPage>(300, 300));
        doc = std::move(other);
    };
    for (const int response: {SAVE, DISCARD}) {
        doc.setFilepath({});
        change();
        close();
        EXPECT_EQ(dialogs.questions.front().labels.front(), "Save As...");
        replaceDocument();
        std::ofstream(dir / "other.xopp") << "old";
        doc.setFilepath(dir / "other.xopp");
        dialogs.answer(response);
        EXPECT_FALSE(closed);
        EXPECT_TRUE(jobs.empty());
        EXPECT_FALSE(dialogs.chooser);
        ASSERT_EQ(dialogs.questions.size(), 1U);
        EXPECT_EQ(dialogs.questions.front().labels.front(), "Save") << "it has a file";
        dialogs.answer(CANCEL);
        EXPECT_EQ(closed, false);
    }

    // Nothing to ask about the one which is open now
    close();
    replaceDocument();
    undoRedo.clearContents();
    dialogs.answer(DISCARD);
    EXPECT_EQ(closed, true);
    EXPECT_TRUE(dialogs.questions.empty());
}

TEST_F(DocumentFilesTest, whatWaitsForAJobTellsTheUserAndLeavesNoQuestionBelow) {
    for (const bool isClose: {true, false}) {
        SCOPED_TRACE(isClose);
        change();
        close();
        ASSERT_EQ(dialogs.questions.size(), 1U);
        blocked = true;
        const int asked = askedWhileBlocked;
        std::optional<bool> second;
        if (isClose) {
            closer->close([&second](bool ok) { second = ok; });
        } else {
            closer->runWhenFree([&second](bool ok) { second = ok; });
        }
        EXPECT_EQ(askedWhileBlocked, asked + 1);
        EXPECT_TRUE(dialogs.questions.empty());
        pump();
        EXPECT_EQ(closed, false);
        EXPECT_FALSE(second);
        closer->cancelWaitingCloses();
        EXPECT_EQ(second, false);
        blocked = false;
    }
}

TEST_F(DocumentFilesTest, anAnswerWaitsForAJobWhichHasStartedSince) {
    for (const int response: {SAVE, DISCARD}) {
        change();
        close();
        blocked = true;
        dialogs.answer(response);
        EXPECT_FALSE(closed);
        EXPECT_FALSE(dialogs.chooser);
        EXPECT_EQ(doc.getPageCount(), 1U);
        blocked = false;
        closer->runWaitingCloses();
        pump();
        ASSERT_EQ(dialogs.questions.size(), 1U);
        dialogs.answer(CANCEL);
        EXPECT_EQ(closed, false);
    }
}

TEST_F(DocumentFilesTest, aCloseWaitsForTheBlockingJob) {
    blocked = true;
    close();
    EXPECT_FALSE(closed);
    EXPECT_TRUE(log.empty());
    blocked = false;
    closer->runWaitingCloses();
    EXPECT_FALSE(closed) << "from the main loop";
    pump();
    EXPECT_EQ(closed, true);
}

TEST_F(DocumentFilesTest, aFailedJobCancelsOnlyTheClosesWhichMayBeCancelled) {
    blocked = true;
    std::optional<bool> forced;
    close();
    closer->close([&](bool ok) { forced = ok; }, true, false);
    closer->cancelWaitingCloses();
    pump();
    EXPECT_EQ(closed, false);
    EXPECT_FALSE(forced);
    blocked = false;
    closer->runWaitingCloses();
    pump();
    EXPECT_EQ(forced, true);
}

TEST_F(DocumentFilesTest, whatNeedsTheDocumentFreeWaitsForTheBlockingJob) {
    std::vector<bool> heard;
    const auto hear = [&](bool isFree) { heard.push_back(isFree); };
    closer->runWhenFree(hear);
    EXPECT_EQ(heard, std::vector<bool>{true});

    heard.clear();
    blocked = true;
    closer->runWhenFree(hear);
    EXPECT_TRUE(heard.empty());
    closer->cancelWaitingCloses();
    EXPECT_EQ(heard, std::vector<bool>{false});

    heard.clear();
    closer->runWhenFree(hear);
    blocked = false;
    closer->runWaitingCloses();
    EXPECT_TRUE(heard.empty()) << "the job is done with the window first";
    while (g_main_context_iteration(nullptr, false)) {}
    EXPECT_EQ(heard, std::vector<bool>{true});
    EXPECT_EQ(log, "") << "nothing was closed";
}

/// At each of its steps
TEST_F(DocumentFilesTest, aRequestEndsOnlyWithItsOwnOwner) {
    std::ofstream(dir / "own.xopp") << "old";
    doc.setFilepath(dir / "own.xopp");
    const int mine = 0;
    const int other = 0;
    enum { WAITING, ASKING, SAVING };
    for (const int step: {WAITING, ASKING, SAVING}) {
        SCOPED_TRACE(step);
        change();
        blocked = step == WAITING;
        closed.reset();
        closer->close([this](bool ok) { closed = ok; }, true, true, false, &mine);
        if (step == SAVING) {
            dialogs.answer(SAVE);
        }
        EXPECT_EQ(closer->isWaiting(), step == WAITING);
        closer->withdraw(&other);
        EXPECT_TRUE(closer->hasRequest());
        const int told = toldThatNobodyWaits;
        closer->withdraw(&mine);
        EXPECT_FALSE(closer->hasRequest());
        EXPECT_FALSE(closed) << "from the main loop";
        pump();
        EXPECT_EQ(closed, false);
        EXPECT_EQ(toldThatNobodyWaits, told + 1);
        EXPECT_TRUE(dialogs.questions.empty());
        blocked = false;
        closer->runWaitingCloses();
        if (step == SAVING) {
            finishJob(true);  // What has begun is saved
        }
        pump();
        EXPECT_TRUE(dialogs.questions.empty());
        EXPECT_EQ(doc.getPageCount(), 1U) << "nothing of it comes later";
    }
}

/// An overtaken one which waits keeps the question of the one which waits now
TEST_F(DocumentFilesTest, aNewerRequestWhichWaitsTooKeepsTheQuestionAboutTheJob) {
    blocked = true;
    close();
    closer->runWhenFree([](bool) {});
    pump();
    EXPECT_EQ(closed, false);
    EXPECT_EQ(toldThatNobodyWaits, 0);
}

/// SaveJob tells its end before it lets the document go
TEST_F(DocumentFilesTest, afterItsSaveACloseWaitsForNothingButOtherJobs) {
    std::ofstream(dir / "own.xopp") << "old";
    doc.setFilepath(dir / "own.xopp");
    for (const bool isOtherRunning: {true, false}) {
        SCOPED_TRACE(isOtherRunning);
        blocked = false;
        change();
        close();
        dialogs.answer(SAVE);
        blocked = true;
        finishJob(true);
        EXPECT_FALSE(closed);
        EXPECT_EQ(askedWhileBlocked, 0) << "the save is no reason to ask";
        blocked = isOtherRunning;
        pump();
        EXPECT_EQ(askedWhileBlocked, isOtherRunning ? 1 : 0);
        if (isOtherRunning) {
            EXPECT_FALSE(closed);
            closer->cancelWaitingCloses();
            EXPECT_EQ(closed, false);
            askedWhileBlocked = 0;
        } else {
            EXPECT_EQ(closed, true);
        }
    }
}

/// An export, which fails right after the save: closing would hide its message
TEST_F(DocumentFilesTest, aFailedJobCallsOffWhatIsToFollowASave) {
    std::ofstream(dir / "own.xopp") << "old";
    doc.setFilepath(dir / "own.xopp");
    change();
    close();
    dialogs.answer(SAVE);
    blocked = true;
    finishJob(true);
    EXPECT_FALSE(closed);
    closer->cancelWaitingCloses();
    EXPECT_EQ(closed, false);
    blocked = false;
    closer->runWaitingCloses();
    pump();
    EXPECT_EQ(closed, false);
    EXPECT_EQ(doc.getPageCount(), 1U);
}

/// However it ends
TEST_F(DocumentFilesTest, theLastWhichWaitsTakesTheQuestionAboutTheJobAlong) {
    blocked = true;
    close();
    const int told = toldThatNobodyWaits;
    closer->cancelWaitingCloses();
    EXPECT_EQ(closed, false);
    pump();
    EXPECT_EQ(toldThatNobodyWaits, told + 1);
}

/// Another document has come while the save ran, and has changes of its own
TEST_F(DocumentFilesTest, aSaveCountsOnlyForTheDocumentItWasOf) {
    std::ofstream(dir / "own.xopp") << "old";
    doc.setFilepath(dir / "own.xopp");
    change();
    close();
    dialogs.answer(SAVE);
    Document other(&handler);
    other.addPage(xoj::test::writeTo(other), std::make_shared<XojPage>(300, 300));
    doc = std::move(other);
    change();
    auto job = std::move(jobs.front());
    jobs.clear();
    job.callback(true);
    pump();
    EXPECT_FALSE(closed);
    EXPECT_EQ(doc.getPageCount(), 1U);
    ASSERT_EQ(dialogs.questions.size(), 1U);
    EXPECT_EQ(dialogs.questions.front().labels.front(), "Save As...");
}

TEST_F(DocumentFilesTest, nothingIsClosedOnceTheProgramEnds) {
    change();
    close(true, false);  // Not even one without "Cancel"
    closer->stop();
    EXPECT_EQ(dialogs.closed, std::vector{1});
    pump();
    EXPECT_EQ(closed, false);
    close();
    EXPECT_EQ(closed, false);
    std::optional<bool> isFree;
    closer->runWhenFree([&](bool ok) { isFree = ok; });
    EXPECT_EQ(isFree, false);
    EXPECT_TRUE(dialogs.questions.empty());
    EXPECT_EQ(doc.getPageCount(), 1U);
}

TEST_F(DocumentFilesTest, aWaitingCloseIsForgottenWithItsOwner) {
    blocked = true;
    close();
    blocked = false;
    closer->runWaitingCloses();
    closer.reset();
    pump();
    EXPECT_FALSE(closed);
}

TEST_F(DocumentFilesTest, anUntitledDocumentAsksWhereToSave) {
    std::optional<bool> saved;
    saver->save([&](bool ok) { saved = ok; });
    ASSERT_TRUE(dialogs.chooser);
    EXPECT_EQ(dialogs.suggested.parent_path(), dir);
    dialogs.chooser(std::nullopt);
    EXPECT_EQ(saved, false);
    EXPECT_TRUE(jobs.empty());

    fs::create_directories(dir / "sub");
    saver->save([&](bool ok) { saved = ok; });
    dialogs.chooser(dir / "sub" / "a.xopp");
    ASSERT_EQ(jobs.size(), 1U);
    EXPECT_EQ(jobs.front().saveAs, dir / "sub" / "a.xopp");
    EXPECT_EQ(settings->getLastSavePath(), dir / "sub");
    finishJob(true);
    EXPECT_EQ(saved, true);
    EXPECT_EQ(log, "end end end saved title ");
}

TEST_F(DocumentFilesTest, theFileOfAnotherProgramIsNoPlaceForAnAutosave) {
    const fs::path document = dir / "own.xopp";
    EXPECT_EQ(autosave->chooseAutosaveFile(document), dir / ".own.autosave.xopp");
    std::ofstream(dir / ".own.autosave.xopp") << "of another one";
    const auto second = autosave->chooseAutosaveFile(document);
    EXPECT_EQ(second, dir / ".own.autosave-2.xopp");

    std::ofstream(second) << "ours";
    autosave->setLastAutosaveFile({second, document}, doc.getContentId());
    EXPECT_EQ(autosave->chooseAutosaveFile(document), second);
    autosave->deleteLastAutosaveFile();
    EXPECT_FALSE(fs::exists(second));
    EXPECT_TRUE(fs::exists(dir / ".own.autosave.xopp"));
}

TEST_F(DocumentFilesTest, aFailedAutosaveIsToldOncePerState) {
    autosave->autosaveFailed("no space", 7);
    autosave->autosaveFailed("no space", 7);
    EXPECT_EQ(dialogs.errors.size(), 1U);
    autosave->autosaveFailed("no space", 8);
    EXPECT_EQ(dialogs.errors.size(), 2U);
}

TEST_F(DocumentFilesTest, theTitleNamesTheDocument) {
    std::vector<std::string> shown;
    bool hasWindow = true;
    WindowTitle title(doc, undoRedo, *settings,
                      {[&] { return hasWindow; }, [] { return size_t{0}; },
                       [&](const std::string& t, const std::string& header, const std::string& subtitle) {
                           shown = {t, header, subtitle};
                       }});
    settings->setPageNumberInTitlebarShown(false);
    settings->setFilepathInTitlebarShown(false);
    title.update();
    EXPECT_EQ(shown, (std::vector<std::string>{"Unsaved Document - Xournal++", "Unsaved Document", ""}));

    doc.setFilepath("/nowhere/a.xopp");
    change();
    settings->setPageNumberInTitlebarShown(true);
    title.update();
    EXPECT_EQ(shown, (std::vector<std::string>{"[1/1]  *a.xopp - Xournal++", "• a.xopp", "/nowhere"}));

    // Made from a file which is not its own
    doc.setFilepath({});
    doc.setMadeFrom("/nowhere/lab.notes.md");
    title.update();
    EXPECT_EQ(shown,
              (std::vector<std::string>{"*lab.notes (Not saved yet) - Xournal++", "• lab.notes (Not saved yet)", ""}));

    hasWindow = false;
    shown.clear();
    title.update();
    EXPECT_TRUE(shown.empty());
}

}  // namespace
