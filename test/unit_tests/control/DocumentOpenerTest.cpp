/*
 * Xournal++
 *
 * Openings which meet other requests to close the document, without a window: the user's answers are made up here
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <config-test.h>
#include <glib.h>
#include <gtest/gtest.h>

#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentReplacer.h"
#include "control/files/DocumentSaver.h"
#include "control/files/FileDialogs.h"
#include "control/importformat/ImportFormatRegistry.h"
#include "control/importformat/NotebookImport.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/zoom/ZoomControl.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/XojPage.h"
#include "undo/EmergencySaveRestore.h"
#include "undo/UndoRedoHandler.h"

#include "DocumentEdit.h"
#include "MadeUpFormat.h"
#include "filesystem.h"

using xoj::importing::ImportedNotebook;
using xoj::test::MadeUpFormat;

namespace {

/// Notes what is asked and leaves it open: the test answers
class FakeDialogs final: public FileDialogs {
public:
    struct Question {
        std::string text;
        xoj::util::move_only_function<void(int)> answer;
        bool isOpen = true;
    };

    void ask(const std::string& question, const std::string&, const std::vector<XojMsgBox::Button>&,
             xoj::util::move_only_function<void(int)> callback, int) override {
        asked.push_back(std::make_shared<Question>(Question{question, std::move(callback)}));
    }
    std::function<void()> askUntilClosed(const std::string& question, const std::string& details,
                                         const std::vector<XojMsgBox::Button>& buttons,
                                         xoj::util::move_only_function<void(int)> callback,
                                         int defaultResponse) override {
        ask(question, details, buttons, std::move(callback), defaultResponse);
        return [q = asked.back()] { q->isOpen = false; };
    }
    void showError(const std::string& message) override { errors.push_back(message); }
    void showMarkup(const std::string& message, GtkMessageType) override {
        errors.push_back(message);
        if (onMarkup) {
            onMarkup();
        }
    }
    void chooseFileToOpen(const std::vector<xoj::importing::ImportFileType>&,
                          std::function<void(fs::path)> callback) override {
        openChooser = std::move(callback);
    }
    void choosePdf(std::function<void(fs::path, bool)>) override {}
    void chooseWhereToSave(fs::path, xoj::util::move_only_function<void(std::optional<fs::path>)> callback) override {
        saveChooser = std::move(callback);
    }

    void answer(size_t n, int response) {
        ASSERT_LT(n, asked.size());
        ASSERT_TRUE(asked[n]->isOpen);
        asked[n]->isOpen = false;
        asked[n]->answer(response);
    }

    std::vector<std::shared_ptr<Question>> asked;
    size_t countOpen() const {
        return static_cast<size_t>(std::ranges::count_if(asked, [](const auto& q) { return q->isOpen; }));
    }

    std::vector<std::string> errors;
    std::function<void()> onMarkup;
    std::function<void(fs::path)> openChooser;
    xoj::util::move_only_function<void(std::optional<fs::path>)> saveChooser;
};

enum Answer { SAVE = 1, DISCARD, CANCEL };

class DocumentOpenerTest: public ::testing::Test {
protected:
    void SetUp() override {
        gchar* tmp = g_dir_make_tmp("xopp-document-opener-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100, 100));

        settings = std::make_unique<Settings>(dir / "settings.xml");
        settings->setLastSavePath(dir);
        settings->setForceZoomToFitOnLoad(false);
        autosave = std::make_unique<Autosave>(
                doc, undoRedo, *settings, scheduler, dialogs, [] { return false; }, dir / "records");
        saver = std::make_unique<DocumentSaver>(
                doc, undoRedo, *settings, *autosave, dialogs,
                DocumentSaver::Host{[] {}, [](auto, auto, auto) {}, [] {}, [](const fs::path&) {}, [] {}});
        closer =
                std::make_unique<DocumentCloser>(doc, undoRedo, *saver, *autosave, dialogs,
                                                 DocumentCloser::Host{[this] { return blocked; }, [] {}, [] {}, [] {},
                                                                      [] {}, [this](auto...) { ++askedWhileBlocked; }});
        replacer = std::make_unique<DocumentReplacer>(
                doc, handler, *settings, zoom, *closer,
                DocumentReplacer::Host{[] { return false; }, [](size_t) {}, [] {}, [](const Document&) {}, [] {}});
        notebooks =
                std::make_shared<xoj::importing::NotebookImport>(*static_cast<MissingPdfQuestion*>(nullptr), dialogs);
        registry.addBuiltin(notebooks);
        format = std::make_shared<MadeUpFormat>("markdown");
        registration = registry.add(format);
        opener = std::make_unique<DocumentOpener>(
                registry, notebooks, *closer, *replacer, dialogs,
                DocumentOpener::Host{[](bool) {},
                                     [](const fs::path&) {},
                                     [this](const fs::path& file) { heardOfOpened.push_back(file); },
                                     {}});
    }
    void TearDown() override {
        pump();
        opener.reset();
        registration.reset();
        replacer.reset();
        closer.reset();
        saver.reset();
        autosave.reset();
        settings.reset();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    static void pump() {
        while (g_main_context_iteration(nullptr, false)) {}
    }
    void change() { undoRedo.addUndoAction(std::make_unique<EmergencySaveRestore>()); }
    fs::path write(const char* name) {
        std::ofstream(dir / name) << name;
        return dir / name;
    }
    std::function<void(bool)> hearInto(std::vector<bool>& heard) {
        return [&heard](bool ok) { heard.push_back(ok); };
    }
    /// The format is done, with a page of this width
    void finish(double width, std::function<void()> opened = {}) {
        auto made = std::make_unique<Document>(&handler);
        made->addPage(xoj::test::writeTo(*made), std::make_shared<XojPage>(width, 100));
        made->setFilepath(dir / "made.xopp");  // Else it is zoomed to fit the window, which is not there
        format->finish(ImportedNotebook{std::move(made), std::move(opened)});
    }
    double pageWidth() { return doc.getPage(0)->getWidth(); }

    fs::path dir;
    DocumentHandler handler;
    Document doc{&handler};
    UndoRedoHandler undoRedo{doc, nullptr};
    XournalScheduler scheduler;
    ZoomControl zoom;
    FakeDialogs dialogs;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<Autosave> autosave;
    std::unique_ptr<DocumentSaver> saver;
    std::unique_ptr<DocumentCloser> closer;
    std::unique_ptr<DocumentReplacer> replacer;
    xoj::importing::ImportFormatRegistry registry;
    std::shared_ptr<xoj::importing::NotebookImport> notebooks;
    std::shared_ptr<MadeUpFormat> format;
    xoj::util::Registration registration;
    std::unique_ptr<DocumentOpener> opener;
    bool blocked = false;
    int askedWhileBlocked = 0;
    std::vector<fs::path> heardOfOpened;  ///< By the host: notebooks only
};

/// The system ends the program, and does not wait for anything else
TEST_F(DocumentOpenerTest, anOpeningGivesWayToACloseWithoutCancel) {
    change();
    std::vector<bool> quit, isFree, opened;
    closer->close(hearInto(quit), true, false);
    for (const bool isBlocked: {false, true}) {
        SCOPED_TRACE(isBlocked);
        blocked = isBlocked;
        isFree.clear();
        opened.clear();
        closer->runWhenFree(hearInto(isFree));
        opener->openFile(write("lab.md"), hearInto(opened));
        pump();
        EXPECT_EQ(isFree, std::vector{false});
        EXPECT_EQ(opened, std::vector{false});
        EXPECT_TRUE(format->started.empty());
        EXPECT_EQ(askedWhileBlocked, 0) << "over the other question";
        ASSERT_EQ(dialogs.asked.size(), 1U);
        EXPECT_TRUE(dialogs.asked[0]->isOpen);
    }
    blocked = false;
    dialogs.answer(0, DISCARD);
    EXPECT_EQ(quit, std::vector{true});
}

TEST_F(DocumentOpenerTest, whatIsDroppedTakesOnlyItsOwnQuestionAway) {
    change();
    std::vector<bool> opened, closed;
    opener->openFile(write("lab.md"), hearInto(opened));
    finish(150);
    dialogs.answer(0, SAVE);
    ASSERT_TRUE(dialogs.saveChooser);
    closer->close(hearInto(closed));
    ASSERT_EQ(dialogs.asked.size(), 2U);
    opener->cancelImport();
    pump();
    EXPECT_EQ(opened, std::vector{false});
    EXPECT_TRUE(dialogs.asked[1]->isOpen);
    EXPECT_TRUE(closed.empty());
    dialogs.saveChooser(std::nullopt);
    pump();
    EXPECT_TRUE(dialogs.asked[1]->isOpen);
    dialogs.answer(1, DISCARD);
    EXPECT_EQ(closed, std::vector{true});
}

TEST_F(DocumentOpenerTest, whoHearsThatItIsOpenMayGoOnWithTheNextOne) {
    std::vector<bool> first, second;
    opener->openFile(write("one.md"), hearInto(first));
    finish(150, [&] { opener->cancelImport(); });
    EXPECT_EQ(pageWidth(), 150);
    EXPECT_EQ(first, std::vector{true}) << "it is open";

    first.clear();
    opener->openFile(write("one.md"), hearInto(first));
    finish(160, [&] { opener->openFile(write("two.md"), hearInto(second)); });
    EXPECT_EQ(pageWidth(), 160);
    EXPECT_EQ(first, std::vector{true});
    EXPECT_TRUE(second.empty());
    EXPECT_EQ(opener->getImportedFile(), dir / "two.md");
    finish(170);
    EXPECT_EQ(second, std::vector{true});
    EXPECT_EQ(pageWidth(), 170);
}

TEST_F(DocumentOpenerTest, whoHearsOfTheEndOfAnOpeningMayBeginAnother) {
    std::vector<bool> second, third;
    opener->openFile(write("one.md"), [&](bool) { opener->openFile(write("three.md"), hearInto(third)); });
    opener->openFile(write("two.md"), hearInto(second));
    EXPECT_EQ(format->started, (std::vector{dir / "one.md", dir / "three.md"}));
    EXPECT_EQ(second, std::vector{false});
    EXPECT_TRUE(third.empty());
    finish(150);
    EXPECT_EQ(third, std::vector{true});

    // Also if it has to wait, and the one between would take its place
    second.clear();
    third.clear();
    opener->openFile(write("one.md"), [&](bool) { opener->openFile(write("three.md"), hearInto(third)); });
    blocked = true;
    opener->openFile(write("two.md"), hearInto(second));
    blocked = false;
    closer->runWaitingCloses();
    pump();
    EXPECT_EQ(second, std::vector{false});
    EXPECT_TRUE(third.empty());
    EXPECT_EQ(opener->getImportedFile(), dir / "three.md");
}

TEST_F(DocumentOpenerTest, aFormatWhichGoesIsCancelledOnce) {
    format->answersCancel = false;
    std::vector<bool> opened;
    opener->openFile(write("lab.md"), hearInto(opened));
    registration.reset();
    EXPECT_EQ(format->cancelled, 1);
    EXPECT_EQ(opened, std::vector{false});
    EXPECT_TRUE(opener->getImportedFile().empty());
}

/// It was to replace the document unasked, but that was before the user drew
TEST_F(DocumentOpenerTest, whatHasWaitedForAJobAsksAboutWhatWasDrawnMeanwhile) {
    blocked = true;
    std::vector<bool> opened;
    opener->openFileWithoutSavingTheCurrentDocument(write("lab.md"), false, -1, hearInto(opened));
    change();
    format->atOnce = [this] { finish(150); };
    blocked = false;
    closer->runWaitingCloses();
    pump();
    ASSERT_EQ(dialogs.asked.size(), 1U);
    dialogs.answer(0, CANCEL);
    EXPECT_EQ(opened, std::vector{false});
    EXPECT_EQ(pageWidth(), 100);
}

/// Also of one which was to replace the document by force
TEST_F(DocumentOpenerTest, forceDoesNotCountForWhatWasDrawnDuringAJob) {
    blocked = true;
    std::vector<bool> opened;
    opener->openFile(write("lab.md"), hearInto(opened), -1, true);
    change();
    format->atOnce = [this] { finish(150); };
    blocked = false;
    closer->runWaitingCloses();
    pump();
    ASSERT_EQ(dialogs.countOpen(), 1U);
    EXPECT_EQ(pageWidth(), 100);
    dialogs.answer(0, CANCEL);
    EXPECT_EQ(opened, std::vector{false});

    // It counts as long as nothing could be drawn
    opener->openFile(dir / "lab.md", hearInto(opened), -1, true);
    EXPECT_EQ(opened, (std::vector{false, true}));
    EXPECT_EQ(pageWidth(), 150);
}

/// Whoever hears of the end of the import is the newest
TEST_F(DocumentOpenerTest, whatBeginsAtTheEndOfAnImportIsNotOverlaid) {
    const auto other = std::make_shared<MadeUpFormat>("other");
    const auto otherRegistration = registry.add(other);
    change();
    std::vector<bool> second, third;
    const std::function<void()> ways[] = {
            [&] { opener->newFile(); },
            [&] { opener->openFileWithoutSavingTheCurrentDocument({}, false, -1, hearInto(third)); }};
    for (const auto& comeBetween: ways) {
        second.clear();
        opener->openFile(write("one.md"), [&](bool) { opener->openFile(write("two.md"), hearInto(second)); });
        ASSERT_EQ(dialogs.countOpen(), 1U);
        comeBetween();
        pump();
        ASSERT_EQ(dialogs.countOpen(), 1U);
        EXPECT_EQ(dialogs.asked.back()->text, "Open two.md with");
        EXPECT_TRUE(second.empty());
        opener->cancelImport();
        pump();
        EXPECT_EQ(second, std::vector{false});
        EXPECT_EQ(pageWidth(), 100);
    }
    EXPECT_EQ(third, std::vector{false});
}

TEST_F(DocumentOpenerTest, theHostHearsOnlyOfWhatIsStillTheNewest) {
    // With an error, which is shown once it is open. It has no path then: the PDF keeps it from being zoomed to fit the
    // window, which is not there
    fs::copy_file(GET_TESTFILE(u8"packaged_xopp/pdfBackground/old.xopp.bg.pdf"), dir / "one.pdf");
    std::ofstream(dir / "one.xopp")
            << R"(<?xml version="1.0"?><xournal creator="t" fileversion="4">)"
               R"(<page width="150" height="100"><background type="pdf" domain="absolute" filename=")"
            << (dir / "one.pdf").string()
            << R"(" pageno="1"/><layer/></page>)"
               R"(<page width="150" height="100"><background type="pixmap" domain="absolute" filename="/nowhere.png"/><layer/></page>)"
               R"(</xournal>)";
    opener->openFile(dir / "one.xopp");
    ASSERT_EQ(dialogs.errors.size(), 1U);
    EXPECT_EQ(heardOfOpened, std::vector{dir / "one.xopp"});

    heardOfOpened.clear();
    dialogs.onMarkup = [this] { opener->openFile(write("lab.md")); };
    std::vector<bool> opened;
    opener->openFile(dir / "one.xopp", hearInto(opened));
    EXPECT_EQ(opened, std::vector{true});
    EXPECT_TRUE(heardOfOpened.empty());
    EXPECT_EQ(opener->getImportedFile(), dir / "lab.md");
}

TEST_F(DocumentOpenerTest, theAnswerToAQuestionWhichWasTakenAwayMeansNothing) {
    change();
    std::vector<bool> first, second;
    closer->close(hearInto(first));
    closer->close(hearInto(second));
    pump();
    ASSERT_FALSE(dialogs.asked[0]->isOpen);
    dialogs.asked[0]->answer(DISCARD);
    pump();
    EXPECT_EQ(first, std::vector{false});
    EXPECT_TRUE(second.empty());
    EXPECT_TRUE(dialogs.asked[1]->isOpen);
}

/// The job is done, but what waited for it has not begun yet
TEST_F(DocumentOpenerTest, aCloseWhichIsOvertakenAfterItsJobDoesNotGoOn) {
    change();
    std::vector<bool> first, second;
    blocked = true;
    closer->close(hearInto(first));
    blocked = false;
    closer->runWaitingCloses();
    closer->close(hearInto(second));
    pump();
    EXPECT_EQ(first, std::vector{false});
    EXPECT_TRUE(second.empty());
    ASSERT_EQ(dialogs.asked.size(), 1U);
    dialogs.answer(0, DISCARD);
    EXPECT_EQ(second, std::vector{true});
}

/// Jobs may end one right after the other
TEST_F(DocumentOpenerTest, aCloseWhichHasWaitedAsksOnce) {
    change();
    blocked = true;
    closer->close([](bool) {});
    blocked = false;
    closer->runWaitingCloses();
    closer->runWaitingCloses();
    pump();
    EXPECT_EQ(dialogs.asked.size(), 1U);
}

TEST_F(DocumentOpenerTest, whatIsNotUrgentWaitsForOpeningsAndQuestions) {
    int ran = 0;
    const auto run = [&ran] { ++ran; };
    opener->runWhenIdle(run);
    EXPECT_EQ(ran, 1);

    opener->openFile(write("lab.md"));
    opener->runWhenIdle(run);
    pump();
    EXPECT_EQ(ran, 1);
    change();
    finish(150);
    pump();
    EXPECT_EQ(ran, 1) << "asked whether to close";
    dialogs.answer(0, CANCEL);
    EXPECT_EQ(ran, 1);
    pump();
    EXPECT_EQ(ran, 2);

    // A close of somebody else. The first one which waited may begin something, for which the next one waits
    closer->close([](bool) {});
    opener->runWhenIdle([&] {
        ++ran;
        opener->openFile(write("lab.md"));
    });
    opener->runWhenIdle(run);
    dialogs.answer(1, CANCEL);
    pump();
    EXPECT_EQ(ran, 3);
    opener->cancelImport();
    pump();
    EXPECT_EQ(ran, 4);

    closer->close([](bool) {});
    opener->runWhenIdle(run);
    closer->stop();
    pump();
    EXPECT_EQ(ran, 4);
}

TEST_F(DocumentOpenerTest, theEndOfARequestLetsWaitingOnesRun) {
    int ran = 0;
    const int owner = 0;
    change();
    closer->close([](bool) {}, false, true, false, &owner);
    opener->runWhenIdle([&ran] { ++ran; });
    closer->withdraw(&owner);
    pump();
    EXPECT_EQ(ran, 1);

    opener->openFile(write("lab.md"));
    pump();  // Its request to wait for jobs is over
    opener->runWhenIdle([&ran] { ++ran; });
    format->finish(xoj::importing::ImportFailure{"Line 3"});
    pump();
    EXPECT_EQ(ran, 2);
}

TEST_F(DocumentOpenerTest, nothingBeginsOnceTheProgramEnds) {
    int ran = 0;
    opener->openFile(write("lab.md"));
    opener->runWhenIdle([this] { closer->stop(); });
    opener->runWhenIdle([&ran] { ++ran; });
    opener->cancelImport();
    pump();
    EXPECT_TRUE(closer->isStopped());
    EXPECT_EQ(ran, 0);
    opener->runWhenIdle([&ran] { ++ran; });
    pump();
    EXPECT_EQ(ran, 0);
}

/// Clocks of file systems are coarse
TEST_F(DocumentOpenerTest, aFileOfAnotherSizeHasChangedWhateverItsTime) {
    change();
    const fs::path file = write("lab.md");
    const auto time = fs::last_write_time(file);
    std::vector<bool> opened;
    opener->openFile(file, hearInto(opened));
    finish(150);
    std::ofstream(file) << "much longer than before";
    fs::last_write_time(file, time);
    dialogs.answer(0, DISCARD);
    EXPECT_EQ(format->started.size(), 2U);
    EXPECT_TRUE(opened.empty());
}

TEST_F(DocumentOpenerTest, aChosenFileWhichIsNotOnThisComputerIsNotIgnored) {
    opener->askToOpenFile();
    ASSERT_TRUE(dialogs.openChooser);
    dialogs.openChooser({});
    ASSERT_EQ(dialogs.errors.size(), 1U);
    EXPECT_NE(dialogs.errors[0].find("not on this computer"), std::string::npos);
}

// --- who is asked may be gone when the answer comes. Poisoned memory shows it, if it is touched then

class DocumentOpenerLifetimeTest: public DocumentOpenerTest {};

TEST_F(DocumentOpenerLifetimeTest, aCloseMayEndTheCloser) {
    opener.reset();
    blocked = true;
    closer->close([this](bool) { closer.reset(); });
    bool hasRun = false;
    closer->close([&hasRun](bool) { hasRun = true; });
    blocked = false;
    closer->runWaitingCloses();
    pump();
    EXPECT_FALSE(closer);
    EXPECT_FALSE(hasRun);
}

TEST_F(DocumentOpenerLifetimeTest, theCloserMayGoBeforeItsSave) {
    opener.reset();
    change();
    bool hasRun = false;
    closer->close([&hasRun](bool) { hasRun = true; });
    dialogs.answer(0, SAVE);
    ASSERT_TRUE(dialogs.saveChooser);
    closer.reset();
    dialogs.saveChooser(std::nullopt);
    EXPECT_FALSE(hasRun);
}

TEST_F(DocumentOpenerLifetimeTest, theRecoveryMayGoBeforeItsAnswers) {
    change();
    auto recovery =
            std::make_unique<WorkRecovery>(*closer, *opener, *autosave, dialogs, [] { return true; }, dir / "records");
    bool hasRun = false;
    recovery->restoreWork(RestoredWork{{write("left.xopp")}, {}, std::nullopt}, [&](RestoredWork*) { hasRun = true; });
    ASSERT_EQ(dialogs.asked.size(), 1U);
    recovery.reset();
    dialogs.answer(0, DISCARD);
    EXPECT_FALSE(hasRun);
}

TEST_F(DocumentOpenerLifetimeTest, whoHearsThatItIsOpenMayEndTheOpener) {
    opener->openFile(write("lab.md"));
    finish(150, [this] { opener.reset(); });
    EXPECT_FALSE(opener);
    EXPECT_EQ(pageWidth(), 150);
}

TEST_F(DocumentOpenerLifetimeTest, whatWaitedMayEndTheOpener) {
    opener->openFile(write("lab.md"));
    int ran = 0;
    opener->runWhenIdle([this] { opener.reset(); });
    opener->runWhenIdle([&ran] { ++ran; });
    opener->cancelImport();
    pump();
    EXPECT_FALSE(opener);
    EXPECT_EQ(ran, 0);
}

TEST_F(DocumentOpenerLifetimeTest, theEndOfAnImportMayEndTheOpenerBeforeANewFile) {
    opener->openFile(write("lab.md"), [this](bool) { opener.reset(); });
    opener->newFile();
    pump();
    EXPECT_FALSE(opener);
    EXPECT_EQ(doc.getPageCount(), 1U);
}

TEST_F(DocumentOpenerLifetimeTest, theEndOfAnImportMayEndTheOpenerBeforeAnEmptyOne) {
    std::vector<bool> heard;
    opener->openFile(write("lab.md"), [this](bool) { opener.reset(); });
    opener->openFileWithoutSavingTheCurrentDocument({}, false, -1, hearInto(heard));
    pump();
    EXPECT_FALSE(opener);
    EXPECT_EQ(heard, std::vector{false});
}

TEST_F(DocumentOpenerLifetimeTest, theEndOfAnImportMayEndTheRecovery) {
    auto recovery =
            std::make_unique<WorkRecovery>(*closer, *opener, *autosave, dialogs, [] { return true; }, dir / "records");
    opener->openFile(write("lab.md"), [&recovery](bool) { recovery.reset(); });
    bool hasRun = false;
    recovery->restoreWork(RestoredWork{{write("left.xopp")}, {}, std::nullopt}, [&](RestoredWork*) { hasRun = true; });
    pump();
    EXPECT_FALSE(recovery);
    EXPECT_FALSE(hasRun);
}

TEST_F(DocumentOpenerLifetimeTest, aFormatMayEndTheOpenerWhenItIsCancelled) {
    format->atCancel = [this] { opener.reset(); };
    opener->openFile(write("lab.md"));
    opener->cancelImport();
    pump();
    EXPECT_FALSE(opener);
}

}  // namespace
