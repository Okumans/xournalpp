/*
 * Xournal++
 *
 * The questions about the document's file which meet something else: another question, a running save, an autosave
 * under way, or the end of the window
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../gui/SidebarGtkFixture.h"
#include "control/AutosaveRecord.h"
#include "control/WorkRecovery.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/importformat/ImportFormatRegistry.h"
#include "control/jobs/AutosaveJob.h"
#include "control/settings/PageTemplateSettings.h"
#include "control/xojfile/SaveHandler.h"
#include "model/DocumentHandler.h"
#include "model/Stroke.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/raii/GObjectSPtr.h"

#include "AnswerQuestion.h"
#include "DocumentEdit.h"
#include "HeldWorker.h"
#include "MadeUpFormat.h"

using namespace xoj::sidebar_test;

namespace {

/// The answers to "This document is not saved yet"
constexpr const char* SAVE = "1";
constexpr const char* DISCARD = "2";
constexpr const char* CANCEL = "3";

std::vector<GtkWindow*> shownWindows(GType type) {
    std::vector<GtkWindow*> found;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l; l = l->next) {
        if (G_TYPE_CHECK_INSTANCE_TYPE(l->data, type) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found.push_back(GTK_WINDOW(l->data));
        }
    }
    g_list_free(list);
    return found;
}

std::vector<GtkWindow*> questions() { return shownWindows(ADW_TYPE_MESSAGE_DIALOG); }
std::vector<GtkWindow*> choosers() { return shownWindows(GTK_TYPE_FILE_CHOOSER); }

std::string headingOf(GtkWindow* question) {
    const char* heading = adw_message_dialog_get_heading(ADW_MESSAGE_DIALOG(question));
    return heading ? heading : "";
}

/// The question whose heading has this text
GtkWindow* question(const std::string& text) {
    for (GtkWindow* q: questions()) {
        if (headingOf(q).find(text) != std::string::npos) {
            return q;
        }
    }
    return nullptr;
}

void answer(GtkWindow* question, const char* response) {
    ASSERT_NO_FATAL_FAILURE(xoj::test::answerQuestion(question, response));
    runMainLoop(100);
}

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

void writeText(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }

/// Of a callback which may come after the test
using Result = std::shared_ptr<std::optional<bool>>;
Result makeResult() { return std::make_shared<std::optional<bool>>(); }
std::function<void(bool)> into(const Result& result) {
    return [result](bool ok) { *result = ok; };
}

class FileQuestionsGtk: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (!window) {
            return;
        }
        dir = fs::temp_directory_path() / "xopp-file-questions";
        records = Util::getStateSubfolder("autosaves");
        emergency = Util::getConfigFile("emergencysave.xopp");
        removeFiles();
        fs::create_directories(dir);
        control->getSettings()->setLastSavePath(dir);
        control->getSettings()->setLastOpenPath(dir);
    }

    void TearDown() override {
        letWorkerGo();
        closeQuestions();
        SidebarGtkFixture::TearDown();
        removeFiles();
    }

    void removeFiles() {
        std::error_code ec;
        if (dir.empty()) {
            return;
        }
        fs::remove_all(dir, ec);
        fs::remove(emergency, ec);
        for (const auto& entry: fs::directory_iterator(records, ec)) {
            fs::remove(entry.path(), ec);
        }
    }

    static void closeQuestions() {
        for (GtkWindow* chooser: choosers()) {
            gtk_window_close(chooser);
        }
        runMainLoop(30);
        for (GtkWindow* q: questions()) {
            gtk_window_destroy(q);
        }
        runMainLoop(30);
    }

    /// From now on, what is queued does not start before letWorkerGo()
    void holdWorker() {
        worker.hold(*control->getScheduler(), JOB_PRIORITY_URGENT);
        isHeld = true;
    }
    void letWorkerGo() {
        if (std::exchange(isHeld, false)) {
            worker.release();
        }
    }

    void draw() {
        PageRef page = control->getDocument()->getPage(0);
        Layer* layer = page->getSelectedLayer();
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(1);
        stroke->addPoint(Point(10, 10));
        stroke->addPoint(Point(50, 50));
        xoj::undo::insertAsStep(*control->getDocument(), *control->getUndoRedoHandler(), page, *layer,
                                std::move(stroke));
    }

    void setFile(const fs::path& file) {
        edit([&] { control->getDocument()->setFilepath(file); });
    }

    size_t pageCount() { return control->getDocument()->getPageCount(); }
    fs::path openFile() { return control->getDocument()->getFilepath(); }

    void queueAutosave() {
        auto* job = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    }

    fs::path dir;
    fs::path records;
    fs::path emergency;
    HeldWorker worker;
    bool isHeld = false;
};

// --- opening

TEST_F(FileQuestionsGtk, openingAgainWhileTheSaveQuestionIsOpenAsksForEach) {
    writeNotebook(dir / "two.xopp", 2);
    writeNotebook(dir / "three.xopp", 3);
    draw();
    const auto first = makeResult();
    const auto second = makeResult();
    control->getDocumentOpener().openFile(dir / "two.xopp", into(first));
    ASSERT_TRUE(waitFor([] { return questions().size() == 1; }));
    GtkWindow* firstQuestion = questions().front();
    control->getDocumentOpener().openFile(dir / "three.xopp", into(second));
    ASSERT_TRUE(waitFor([] { return questions().size() == 2; }));
    GtkWindow* secondQuestion = questions().front() == firstQuestion ? questions().back() : questions().front();

    answer(secondQuestion, DISCARD);
    EXPECT_EQ(*second, true);
    EXPECT_EQ(pageCount(), 3U);
    EXPECT_FALSE(first->has_value());

    answer(firstQuestion, CANCEL);
    EXPECT_EQ(*first, false);
    EXPECT_EQ(pageCount(), 3U);
    EXPECT_EQ(openFile(), dir / "three.xopp");
}

TEST_F(FileQuestionsGtk, openingDuringASaveWaitsForIt) {
    writeNotebook(dir / "two.xopp", 2);
    setFile(dir / "own.xopp");
    draw();
    holdWorker();
    const auto saved = makeResult();
    const auto opened = makeResult();
    control->getDocumentSaver().save(into(saved));
    control->getDocumentOpener().openFile(dir / "two.xopp", into(opened));
    runMainLoop();
    EXPECT_FALSE(saved->has_value());
    EXPECT_FALSE(opened->has_value());
    EXPECT_TRUE(questions().empty());
    EXPECT_EQ(openFile(), dir / "own.xopp");

    letWorkerGo();
    ASSERT_TRUE(waitFor([&] { return opened->has_value(); }));
    EXPECT_EQ(*saved, true);
    EXPECT_EQ(*opened, true);
    EXPECT_TRUE(questions().empty()) << "everything was saved";
    EXPECT_EQ(openFile(), dir / "two.xopp");
    EXPECT_TRUE(fs::exists(dir / "own.xopp"));
}

/// The file which is open is opened again: what was saved a moment ago is what is read
TEST_F(FileQuestionsGtk, openingTheOpenFileAgainAfterSavingShowsWhatWasSaved) {
    const fs::path file = dir / "own.xopp";
    writeNotebook(file, 1);
    const auto first = makeResult();
    control->getDocumentOpener().openFile(file, into(first));
    ASSERT_EQ(*first, true);
    draw();
    const auto again = makeResult();
    control->getDocumentOpener().openFile(file, into(again));
    ASSERT_TRUE(waitFor([] { return question("not saved yet") != nullptr; }));
    answer(question("not saved yet"), SAVE);
    ASSERT_TRUE(waitFor([&] { return again->has_value(); }));
    EXPECT_EQ(*again, true);
    EXPECT_EQ(openFile(), file);
    EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size(), 1U);
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
}

/// The notebook beside a PDF is opened in its place, also if it is the one being saved
TEST_F(FileQuestionsGtk, openingThePdfOfTheOpenNotebookAfterSavingShowsWhatWasSaved) {
    writeNotebook(dir / "lecture.xopp", 1);
    writeText(dir / "lecture.pdf", "never read");
    const auto first = makeResult();
    control->getDocumentOpener().openFile(dir / "lecture.pdf", into(first));
    ASSERT_EQ(*first, true);
    EXPECT_EQ(openFile(), dir / "lecture.xopp");
    draw();
    const auto again = makeResult();
    control->getDocumentOpener().openFile(dir / "lecture.pdf", into(again));
    ASSERT_TRUE(waitFor([] { return question("not saved yet") != nullptr; }));
    answer(question("not saved yet"), SAVE);
    ASSERT_TRUE(waitFor([&] { return again->has_value(); }));
    EXPECT_EQ(*again, true);
    EXPECT_EQ(openFile(), dir / "lecture.xopp");
    EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size(), 1U);
}

TEST_F(FileQuestionsGtk, aFileWhichCannotBeOpenedCostsNoQuestion) {
    writeText(dir / "damaged.xopp", "no notebook");
    writeText(dir / "damaged.xopt", "no template");
    writeText(dir / "scan.pdf", "no PDF");  // Another name: the notebook beside a PDF is opened in its place
    writeText(dir / "damaged.png", "no picture");
    writeText(dir / "lab.md", "# Lab");
    draw();
    for (const char* name: {"damaged.xopp", "damaged.xopt", "scan.pdf", "damaged.png", "lab.md", "missing.xopp"}) {
        SCOPED_TRACE(name);
        const auto result = makeResult();
        control->getDocumentOpener().openFile(dir / name, into(result));
        EXPECT_EQ(*result, false);
        EXPECT_EQ(questions().size(), 1U);
        EXPECT_NE(question(name), nullptr);
        EXPECT_EQ(pageCount(), 1U);
        EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());
        EXPECT_EQ(control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size(), 1U);
        closeQuestions();
    }
}

/// Of each format
TEST_F(FileQuestionsGtk, cancelKeepsTheOpenNotebookAndItsChanges) {
    writeNotebook(dir / "two.xopp", 2);
    writeText(dir / "page.xopt", control->getSettings()->getPageTemplateSettings().toString());
    draw();
    for (const char* name: {"two.xopp", "page.xopt"}) {
        SCOPED_TRACE(name);
        const auto result = makeResult();
        control->getDocumentOpener().openFile(dir / name, into(result));
        ASSERT_EQ(questions().size(), 1U);
        EXPECT_FALSE(result->has_value());
        answer(question("not saved yet"), CANCEL);
        EXPECT_EQ(*result, false);
        EXPECT_EQ(pageCount(), 1U);
        EXPECT_TRUE(openFile().empty());
        EXPECT_TRUE(control->getDocument()->getMadeFrom().empty());
        EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());

        control->getDocumentOpener().openFile(dir / name, into(result));
        answer(question("not saved yet"), DISCARD);
        EXPECT_EQ(*result, true);
        EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
        control->getDocumentOpener().newFile();
        draw();
    }
}

/// The PDF alone was open, and its notebook is made by the answer
TEST_F(FileQuestionsGtk, aNotebookSavedBesideThePdfMeanwhileIsTheOneWhichIsOpened) {
    cairo_surface_t* surface = cairo_pdf_surface_create((dir / "lecture.pdf").string().c_str(), 200, 200);
    cairo_t* cr = cairo_create(surface);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    draw();
    const auto result = makeResult();
    control->getDocumentOpener().openFile(dir / "lecture.pdf", into(result));
    ASSERT_NE(question("not saved yet"), nullptr);
    writeNotebook(dir / "lecture.xopp", 3);
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*result, true);
    EXPECT_EQ(openFile(), dir / "lecture.xopp");
    EXPECT_EQ(pageCount(), 3U);
}

TEST_F(FileQuestionsGtk, theFileIsChosenBeforeTheChangesAreAskedAbout) {
    draw();
    control->getDocumentOpener().askToOpenFile();
    ASSERT_TRUE(waitFor([] { return !choosers().empty(); }));
    EXPECT_TRUE(questions().empty());
}

TEST_F(FileQuestionsGtk, openingByForceAsksNothing) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    const auto result = makeResult();
    control->getDocumentOpener().openFile(dir / "two.xopp", into(result), -1, true);
    EXPECT_EQ(*result, true);
    EXPECT_TRUE(questions().empty());
    EXPECT_EQ(pageCount(), 2U);

    // and a file which cannot be read leaves the changes
    draw();
    writeText(dir / "damaged.xopp", "no notebook");
    control->getDocumentOpener().openFile(dir / "damaged.xopp", into(result), -1, true);
    EXPECT_EQ(*result, false);
    EXPECT_EQ(pageCount(), 2U);
    EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());
}

/// Notebooks are also read under these names
TEST_F(FileQuestionsGtk, aNotebookIsOpenedWithCapitalsAsABackupAndWithoutAnEnding) {
    for (const char* name: {"CAPITALS.XOPP", "backup.xopp~", "backup.xoj~", "without", "writer.moj", "notes.bak"}) {
        SCOPED_TRACE(name);
        writeNotebook(dir / "two.xopp", 2);
        fs::rename(dir / "two.xopp", dir / name);
        control->getDocumentOpener().newFile();
        EXPECT_EQ(pageCount(), 1U);
        const auto result = makeResult();
        control->getDocumentOpener().openFile(dir / name, into(result));
        EXPECT_EQ(*result, true);
        EXPECT_EQ(pageCount(), 2U);
        closeQuestions();
    }
}

// --- a format of a plugin, which takes its time

class SlowImport: public FileQuestionsGtk {
protected:
    void SetUp() override {
        FileQuestionsGtk::SetUp();
        if (!window) {
            return;
        }
        file = dir / "lab.md";
        writeText(file, "# Lab");
        format = std::make_shared<xoj::test::MadeUpFormat>("markdown");
        registration = control->getImportFormats().add(format);
    }
    void TearDown() override {
        registration.reset();
        FileQuestionsGtk::TearDown();
    }

    Result open(const fs::path& path) {
        const auto result = makeResult();
        control->getDocumentOpener().openFile(path, into(result));
        return result;
    }
    void expectTheOpenNotebookWithItsChanges() {
        EXPECT_EQ(pageCount(), 1U);
        EXPECT_TRUE(control->getUndoRedoHandler()->isChanged());
        EXPECT_TRUE(control->getDocument()->getMadeFrom().empty());
        EXPECT_TRUE(control->getDocumentOpener().getImportedFile().empty());
    }

    fs::path file;
    std::shared_ptr<xoj::test::MadeUpFormat> format;
    xoj::util::Registration registration;
};

TEST_F(SlowImport, theNotebookComesWhenItIsReadyAndNotWithoutAQuestion) {
    const auto result = open(file);
    EXPECT_EQ(format->started, std::vector<fs::path>{file});
    EXPECT_EQ(control->getDocumentOpener().getImportedFile(), file);
    draw();  // while it reads
    EXPECT_TRUE(questions().empty());
    format->finish(3, file);
    ASSERT_NE(question("not saved yet"), nullptr);
    EXPECT_EQ(pageCount(), 1U);
    EXPECT_EQ(format->opened, 0);
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*result, true);
    EXPECT_EQ(pageCount(), 3U);
    EXPECT_EQ(format->opened, 1);
    EXPECT_TRUE(openFile().empty());
    EXPECT_EQ(control->getDocument()->getMadeFrom(), file);
    EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
    EXPECT_STREQ(gtk_window_get_title(control->getGtkWindow()), "lab (Not saved yet) - Xournal++");
}

TEST_F(SlowImport, whatComesMeanwhileCancelsIt) {
    writeNotebook(dir / "two.xopp", 2);
    const auto byAnother = open(file);
    const auto other = open(dir / "two.xopp");
    EXPECT_EQ(*byAnother, false);
    EXPECT_EQ(*other, true);
    EXPECT_EQ(pageCount(), 2U);

    const auto byNew = open(file);
    control->getDocumentOpener().newFile();
    EXPECT_EQ(*byNew, false);
    EXPECT_EQ(pageCount(), 1U);

    draw();
    const auto byRemoval = open(file);
    registration.reset();
    EXPECT_EQ(*byRemoval, false);
    expectTheOpenNotebookWithItsChanges();
    EXPECT_TRUE(questions().empty());

    registration = control->getImportFormats().add(format);
    const auto byQuit = open(file);
    control->quit();
    EXPECT_EQ(*byQuit, false);
    ASSERT_NE(question("not saved yet"), nullptr);
    answer(question("not saved yet"), CANCEL);
    expectTheOpenNotebookWithItsChanges();
    EXPECT_FALSE(format->isReading());
}

/// A format which does not keep its word must not hold the program
TEST_F(SlowImport, oneWhichDoesNotAnswerIsCancelledAndNotHeardLater) {
    draw();
    format->answersCancel = false;
    const auto result = open(file);
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*result, false);
    format->finish(3);
    EXPECT_TRUE(questions().empty());
    expectTheOpenNotebookWithItsChanges();
}

TEST_F(SlowImport, aFailureNamesThePluginAndCostsNothing) {
    draw();
    const auto failed = open(file);
    format->finish(xoj::importing::ImportFailure{"Line 3 <is> wrong."});
    EXPECT_EQ(*failed, false);
    ASSERT_NE(question("Cannot open lab.md"), nullptr);
    EXPECT_STREQ(adw_message_dialog_get_body(ADW_MESSAGE_DIALOG(question("Cannot open lab.md"))),
                 "Line 3 <is> wrong.\n\nRead by the plugin \"Plugin of markdown\"");
    expectTheOpenNotebookWithItsChanges();
    closeQuestions();

    format->atOnce = [] { throw std::runtime_error("no memory"); };
    EXPECT_EQ(*open(file), false);
    EXPECT_NE(question("Cannot open lab.md"), nullptr);
    expectTheOpenNotebookWithItsChanges();
    closeQuestions();

    // An answer and then an exception: the answer counts
    format->atOnce = [this] {
        format->finish(xoj::importing::ImportCancelled{});
        throw std::runtime_error("too late");
    };
    EXPECT_EQ(*open(file), false);
    EXPECT_TRUE(questions().empty());
    expectTheOpenNotebookWithItsChanges();
}

TEST_F(SlowImport, ofTwoFormatsTheUserChooses) {
    const auto other = std::make_shared<xoj::test::MadeUpFormat>("other");
    auto otherRegistration = control->getImportFormats().add(other);
    const auto chosen = open(file);
    ASSERT_NE(question("Open lab.md with"), nullptr);
    answer(question("Open lab.md with"), "2");
    EXPECT_TRUE(format->started.empty());
    ASSERT_TRUE(other->isReading());
    other->finish(2, file);
    EXPECT_EQ(*chosen, true);
    EXPECT_EQ(pageCount(), 2U);

    const auto cancelled = open(file);
    answer(question("Open lab.md with"), std::to_string(GTK_RESPONSE_CANCEL).c_str());
    EXPECT_EQ(*cancelled, false);
    EXPECT_EQ(pageCount(), 2U);

    const auto gone = open(file);
    otherRegistration.reset();
    answer(question("Open lab.md with"), "2");
    EXPECT_EQ(*gone, false);
    EXPECT_EQ(other->started.size(), 1U);
    EXPECT_TRUE(format->started.empty());
}

/// As at the start of the program: there is no document yet
TEST_F(SlowImport, withoutADocumentAnEmptyOneIsShownMeanwhile) {
    control->getDocumentCloser().closeDocument();
    ASSERT_EQ(pageCount(), 0U);
    const auto result = makeResult();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, into(result));
    EXPECT_EQ(pageCount(), 1U);
    EXPECT_EQ(*result, false) << "the program does not wait for the file";
    draw();
    format->finish(3, file);
    ASSERT_NE(question("not saved yet"), nullptr);
    answer(question("not saved yet"), CANCEL);
    expectTheOpenNotebookWithItsChanges();
    EXPECT_EQ(format->opened, 0);
}

TEST_F(SlowImport, theWindowMayGoWhileItReads) {
    const auto result = open(file);
    registration = {};  // as plugins end before the window
    EXPECT_EQ(*result, false);
    registration = control->getImportFormats().add(format);
    const auto last = open(file);
    EXPECT_TRUE(format->isReading());
    // TearDown() ends the program
}

// --- closing during a save

class CloseDuringSave: public FileQuestionsGtk, public ::testing::WithParamInterface<const char*> {};

TEST_P(CloseDuringSave, asksAboutWhatWasDrawnMeanwhile) {
    setFile(dir / "own.xopp");
    draw();
    holdWorker();
    const auto saved = makeResult();
    const auto closed = makeResult();
    control->getDocumentSaver().save(into(saved));
    draw();
    control->getDocumentCloser().close(into(closed), true);
    runMainLoop();
    EXPECT_FALSE(closed->has_value());
    EXPECT_TRUE(questions().empty()) << "asked while the save runs";

    letWorkerGo();
    ASSERT_TRUE(waitFor([] { return question("not saved yet") != nullptr; }));
    EXPECT_EQ(*saved, true);
    EXPECT_FALSE(closed->has_value());
    const auto firstSave = fs::file_size(dir / "own.xopp");

    const std::string response = GetParam();
    answer(question("not saved yet"), GetParam());
    ASSERT_TRUE(waitFor([&] { return closed->has_value(); }));
    EXPECT_EQ(*closed, response != CANCEL);
    EXPECT_EQ(pageCount(), response == CANCEL ? 1U : 0U);
    EXPECT_EQ(control->getUndoRedoHandler()->isChanged(), response == CANCEL);
    if (response == SAVE) {
        EXPECT_GT(fs::file_size(dir / "own.xopp"), firstSave);
    } else {
        EXPECT_EQ(fs::file_size(dir / "own.xopp"), firstSave);
    }
}

INSTANTIATE_TEST_SUITE_P(Answers, CloseDuringSave, ::testing::Values(SAVE, DISCARD, CANCEL));

TEST_F(FileQuestionsGtk, aFailedSaveKeepsTheDocumentWhichWasToBeClosed) {
    setFile(dir / "no such folder" / "own.xopp");
    draw();
    holdWorker();
    const auto saved = makeResult();
    const auto closed = makeResult();
    control->getDocumentSaver().save(into(saved));
    control->getDocumentCloser().close(into(closed), true);
    letWorkerGo();
    ASSERT_TRUE(waitFor([&] { return closed->has_value() && saved->has_value(); }));
    EXPECT_EQ(*saved, false);
    EXPECT_EQ(*closed, false);
    EXPECT_EQ(pageCount(), 1U);
    ASSERT_TRUE(waitFor([] { return questions().size() == 1; })) << "the error, and no question";
    EXPECT_EQ(question("not saved yet"), nullptr);
}

// --- the end

TEST_F(FileQuestionsGtk, quittingWithAnAutosaveUnderWayLeavesNoFile) {
    writeNotebook(dir / "own.xopp", 1);
    setFile(dir / "own.xopp");
    draw();
    holdWorker();
    queueAutosave();
    control->quit();
    ASSERT_TRUE(waitFor([] { return question("not saved yet") != nullptr; }));
    letWorkerGo();  // the autosave runs while the question is open, or is written after the answer
    answer(question("not saved yet"), DISCARD);
    ASSERT_TRUE(waitFor([&] { return pageCount() == 0; }));
    runMainLoop();
    EXPECT_EQ(std::distance(fs::directory_iterator(dir), fs::directory_iterator()), 1) << "only the document";
    EXPECT_TRUE(fs::is_empty(records));
}

struct Question {
    const char* name;
    /// Makes the program ask, `result` is of the callback, if there is one
    void (*ask)(Control& control, const fs::path& dir, const Result& result);
    /// Of the question; empty: it is a file chooser
    const char* heading;
};

std::string notebook(const std::string& version, const std::string& background) {
    return "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"" + version +
           "\">\n<page width=\"595\" height=\"842\">\n<background " + background +
           "/>\n<layer/>\n</page>\n</xournal>\n";
}

const char* const PLAIN = "type=\"solid\" color=\"#ffffffff\" style=\"plain\"";

/// 8 is a file with data of plugins, see FILE_FORMAT_VERSION_WITH_PLUGIN_DATA
TEST_F(FileQuestionsGtk, onlyAFileNewerThanThoseWithDataOfPluginsIsAQuestion) {
    for (const char* version: {"7", "8", "9"}) {
        const fs::path file = dir / (std::string(version) + ".xoj");
        writeText(file, notebook(version, PLAIN));
        const auto result = makeResult();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, into(result));
        if (version[0] == '9') {
            ASSERT_TRUE(waitFor([] { return question("File version mismatch") != nullptr; }));
            EXPECT_FALSE(result->has_value());
            answer(question("File version mismatch"), "1");
        }
        EXPECT_TRUE(questions().empty()) << version;
        EXPECT_EQ(*result, true) << version;
    }
}

const Question QUESTIONS[] = {
        {"unsaved", [](Control& c, const fs::path&, const Result& r) { c.getDocumentCloser().close(into(r), true); },
         "not saved yet"},
        {"missingPdf",
         [](Control& c, const fs::path& dir, const Result&) {
             writeText(dir / "pdf.xoj",
                       notebook("4", "type=\"pdf\" domain=\"absolute\" filename=\"/nowhere/gone.pdf\" pageno=\"1\""));
             c.getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / "pdf.xoj", false, -1, [](bool) {});
         },
         "Missing PDF background file"},
        {"newerVersion",
         [](Control& c, const fs::path& dir, const Result& r) {
             writeText(dir / "new.xoj", notebook("999", PLAIN));
             c.getDocumentOpener().openFileWithoutSavingTheCurrentDocument(dir / "new.xoj", false, -1, into(r));
         },
         "File version mismatch"},
        {"externalChange",
         [](Control& c, const fs::path& dir, const Result& r) {
             const fs::path file = dir / "own.xopp";
             writeNotebook(file, 1);
             c.getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, [](bool) {});
             writeNotebook(file, 3);
             fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(10));
             c.getDocumentSaver().save(into(r));
         },
         "changed by another program"},
        {"emergencySave",
         [](Control& c, const fs::path&, const Result&) {
             writeNotebook(Util::getConfigFile("emergencysave.xopp"), 1);
             c.getWorkRecovery().offerAll();
         },
         "Recovery file detected"},
        {"autosave",
         [](Control& c, const fs::path& dir, const Result&) {
             writeNotebook(dir / ".left.autosave.xopp", 1);
             {  // its lock is free afterwards, as after a program which was killed
                 AutosaveRecord record(Util::getStateSubfolder("autosaves"));
                 ASSERT_TRUE(record.write({dir / ".left.autosave.xopp", dir / "left.xopp"}));
             }
             c.getWorkRecovery().offerAll();
         },
         "Restore autosaved work?"},
        {"whereToSave", [](Control& c, const fs::path&, const Result& r) { c.getDocumentSaver().saveAs(into(r)); }, ""},
        {"whatToOpen",
         [](Control& c, const fs::path&, const Result&) {
             c.getUndoRedoHandler()->clearContents();
             c.getDocumentOpener().askToOpenFile();
         },
         ""},
        {"whichPdf",
         [](Control& c, const fs::path&, const Result&) {
             c.getUndoRedoHandler()->clearContents();
             c.getDocumentOpener().askToAnnotatePdf();
         },
         ""},
};

std::ostream& operator<<(std::ostream& out, const Question& q) { return out << q.name; }

class QuestionAtTheEnd: public FileQuestionsGtk, public ::testing::WithParamInterface<Question> {};

/// The window and the control go while a question is open and an autosave is under way. The answer comes after that.
TEST_P(QuestionAtTheEnd, theAnswerComesTooLate) {
    draw();
    const auto result = makeResult();
    GetParam().ask(*control, dir, result);
    const std::string heading = GetParam().heading;
    ASSERT_TRUE(waitFor([&] { return heading.empty() ? !choosers().empty() : question(heading) != nullptr; }));
    holdWorker();
    queueAutosave();

    // Weak: with GTK 4.14, a dialog which is held longer than its parent crashes when it is let go
    const std::vector<GtkWindow*> asked = heading.empty() ? choosers() : questions();
    std::vector<GWeakRef> open(asked.size());
    for (size_t i = 0; i < asked.size(); ++i) {
        g_weak_ref_init(&open[i], asked[i]);
    }
    std::thread release([this] {
        g_usleep(200000);
        letWorkerGo();
    });
    const PoisonFreedMemory poison;
    window.reset();
    control.reset();
    release.join();

    for (GWeakRef& weak: open) {
        const xoj::util::GObjectSPtr<GtkWindow> w(static_cast<GtkWindow*>(g_weak_ref_get(&weak)), xoj::util::adopt);
        g_weak_ref_clear(&weak);
        if (!w || !gtk_widget_get_visible(GTK_WIDGET(w.get()))) {
            continue;
        }
        if (ADW_IS_MESSAGE_DIALOG(w.get())) {
            adw_message_dialog_response(ADW_MESSAGE_DIALOG(w.get()), "1");
        } else {
            gtk_window_close(w.get());
        }
    }
    runMainLoop(300);
    EXPECT_FALSE(result->has_value());
    EXPECT_FALSE(fs::exists(dir / ".own.autosave.xopp"));
}

INSTANTIATE_TEST_SUITE_P(Questions, QuestionAtTheEnd, ::testing::ValuesIn(QUESTIONS),
                         [](const auto& info) { return std::string(info.param.name); });

}  // namespace
