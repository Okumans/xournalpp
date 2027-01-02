/*
 * Xournal++
 *
 * The questions about the document's file which meet something else: another question, a running save, an autosave
 * under way, or the end of the window
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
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
#include "control/actions/ActionDatabase.h"
#include "control/files/Autosave.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/files/DocumentSaver.h"
#include "control/importformat/ImportFormatRegistry.h"
#include "control/jobs/AutosaveJob.h"
#include "control/settings/PageTemplateSettings.h"
#include "control/toolstyle/ToolController.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"
#include "gui/inputdevices/PositionInputData.h"
#include "model/DocumentHandler.h"
#include "model/DocumentListener.h"
#include "model/Stroke.h"
#include "undo/ElementSteps.h"
#include "undo/UndoRedoHandler.h"
#include "util/PathUtil.h"
#include "util/Registration.h"
#include "util/Util.h"
#include "util/raii/GObjectSPtr.h"

#include "AnswerQuestion.h"
#include "DocumentEdit.h"
#include "ExportStart.h"
#include "HeldExport.h"
#include "HeldWorker.h"
#include "MadeUpFormat.h"

using namespace xoj::sidebar_test;

namespace {

/// The answers to "This document is not saved yet"
constexpr const char* SAVE = "1";
constexpr const char* DISCARD = "2";
constexpr const char* CANCEL = "3";
constexpr const char* LATER = "-6";  // GTK_RESPONSE_CANCEL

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

void writePdf(const fs::path& path, int pages) {
    cairo_surface_t* surface = cairo_pdf_surface_create(path.string().c_str(), 200, 200);
    cairo_t* cr = cairo_create(surface);
    for (int i = 0; i < pages; ++i) {
        cairo_show_page(cr);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

std::string notebook(const std::string& version, const std::string& background) {
    return "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"" + version +
           "\">\n<page width=\"595\" height=\"842\">\n<background " + background +
           "/>\n<layer/>\n</page>\n</xournal>\n";
}

const char* const PLAIN = "type=\"solid\" color=\"#ffffffff\" style=\"plain\"";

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
    void holdWorker() { worker.emplace().hold(*control->getScheduler(), JOB_PRIORITY_URGENT); }
    void letWorkerGo() {
        if (worker) {
            worker->release();
            worker.reset();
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
    size_t strokeCount() { return control->getDocument()->getPage(0)->getSelectedLayer()->getElementsView().size(); }
    fs::path openFile() { return control->getDocument()->getFilepath(); }

    void queueAutosave() {
        auto* job = new AutosaveJob(control->getAutosave());
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    }

    fs::path dir;
    fs::path records;
    fs::path emergency;
    std::optional<HeldWorker> worker;
};

// --- opening

/// There is one question, and it is that of the newest opening. Else an old answer meets a document it does not know
TEST_F(FileQuestionsGtk, aNewerOpeningTakesThePlaceOfTheOneWhichAsks) {
    writeNotebook(dir / "two.xopp", 2);
    writeNotebook(dir / "three.xopp", 3);
    draw();
    const auto first = makeResult();
    const auto second = makeResult();
    control->getDocumentOpener().openFile(dir / "two.xopp", into(first));
    ASSERT_EQ(questions().size(), 1U);
    control->getDocumentOpener().openFile(dir / "three.xopp", into(second));
    runMainLoop();
    ASSERT_EQ(questions().size(), 1U);
    EXPECT_EQ(*first, false);
    EXPECT_FALSE(second->has_value());

    answer(questions().front(), DISCARD);
    EXPECT_EQ(*second, true);
    EXPECT_EQ(openFile(), dir / "three.xopp");
    draw();
    runMainLoop();
    EXPECT_TRUE(questions().empty());
    EXPECT_EQ(openFile(), dir / "three.xopp");
    EXPECT_EQ(strokeCount(), 1U);
}

TEST_F(FileQuestionsGtk, theNewestCloseAsks) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    control->getDocumentOpener().newFile();
    control->getDocumentOpener().newFile();
    runMainLoop();
    ASSERT_EQ(questions().size(), 1U);
    control->quit();
    runMainLoop();
    ASSERT_EQ(questions().size(), 1U);
    const auto opened = makeResult();
    control->getDocumentOpener().openFile(dir / "two.xopp", into(opened));
    runMainLoop();
    ASSERT_EQ(questions().size(), 1U);
    answer(questions().front(), CANCEL);
    EXPECT_EQ(*opened, false);
    EXPECT_TRUE(questions().empty());
    EXPECT_EQ(strokeCount(), 1U);

    // The end of the program was called off, and can be asked for again
    control->quit();
    runMainLoop();
    ASSERT_EQ(questions().size(), 1U);
    answer(questions().front(), CANCEL);
}

/// Also one which asks nothing itself
TEST_F(FileQuestionsGtk, whatOpensWithoutAQuestionTakesTheOldOneAway) {
    writeNotebook(dir / "three.xopp", 3);
    for (const fs::path& file: {dir / "three.xopp", fs::path{}}) {
        SCOPED_TRACE(file);
        draw();
        const auto closed = makeResult();
        control->getDocumentCloser().close(into(closed), true);
        ASSERT_NE(question("not saved yet"), nullptr);
        const auto opened = makeResult();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, into(opened));
        runMainLoop();
        EXPECT_EQ(*opened, true);
        EXPECT_EQ(*closed, false);
        EXPECT_TRUE(questions().empty());
        EXPECT_EQ(openFile(), file);
        EXPECT_FALSE(control->getUndoRedoHandler()->isChanged());
    }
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
    writePdf(dir / "lecture.pdf", 1);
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
    EXPECT_STREQ(adw_message_dialog_get_default_response(ADW_MESSAGE_DIALOG(question("Open lab.md with"))), "1")
            << "Enter takes the first one";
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

// --- what happens to the file while the question is open

TEST_F(SlowImport, aFileOfAnyFormatWhichHasChangedIsReadAgain) {
    const auto openAndChange = [&](const fs::path& path, const std::function<void()>& change) {
        draw();
        const auto result = open(path);
        if (format->isReading()) {
            format->finish(1, path);
        }
        ASSERT_NE(question("not saved yet"), nullptr);
        change();
        answer(question("not saved yet"), DISCARD);
        if (format->isReading()) {
            format->finish(4, path);
            ASSERT_NE(question("not saved yet"), nullptr) << "the user may have drawn meanwhile";
            answer(question("not saved yet"), DISCARD);
        }
        EXPECT_EQ(*result, true);
    };
    writePdf(dir / "slides.pdf", 1);
    openAndChange(dir / "slides.pdf", [&] { writePdf(dir / "slides.pdf", 3); });
    EXPECT_EQ(pageCount(), 3U);

    writeText(dir / "old.xoj", notebook("1", PLAIN));
    openAndChange(dir / "old.xoj", [&] {
        std::string text = notebook("1", PLAIN);
        const auto page = text.substr(text.find("<page"), text.find("</xournal>") - text.find("<page"));
        writeText(dir / "old.xoj", text.insert(text.find("<page"), page));
    });
    EXPECT_EQ(pageCount(), 2U);

    openAndChange(file, [&] { writeText(file, "# Lab, second version"); });
    EXPECT_EQ(pageCount(), 4U);
    EXPECT_EQ(format->started.size(), 2U);
}

TEST_F(FileQuestionsGtk, aFileWhichIsGoneWhenTheQuestionIsAnsweredIsNotOpened) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    const auto result = makeResult();
    control->getDocumentOpener().openFile(dir / "two.xopp", into(result));
    fs::remove(dir / "two.xopp");
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*result, false);
    EXPECT_NE(question("That file does not exist"), nullptr);
    EXPECT_TRUE(openFile().empty());
    EXPECT_EQ(strokeCount(), 1U);
}

/// Of a plugin which was switched off while the question was open
TEST_F(SlowImport, aFormatWhichIsGoneDoesNotReadAgain) {
    draw();
    const auto result = open(file);
    format->finish(3, file);
    registration.reset();
    writeText(file, "# Lab, second version");
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*result, false);
    EXPECT_EQ(format->started.size(), 1U);
    EXPECT_NE(question("Cannot open lab.md"), nullptr);
    EXPECT_EQ(strokeCount(), 1U);
}

// --- while a file is read

/// Nothing of the window hears of it
TEST_F(FileQuestionsGtk, readingAFileChangesNothingInTheWindow) {
    struct Listener final: DocumentListener {
        void documentChanged(DocumentChangeType) override { ++heard; }
        void pageInserted(size_t, const PageRef&) override { ++heard; }
        void pageDeleted(size_t) override { ++heard; }
        int heard = 0;
    } listener;
    writeNotebook(dir / "two.xopp", 2);
    writePdf(dir / "slides.pdf", 2);
    writeText(dir / "page.xopt", control->getSettings()->getPageTemplateSettings().toString());
    cairo_surface_t* picture = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 30);
    ASSERT_EQ(cairo_surface_write_to_png(picture, (dir / "photo.png").string().c_str()), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(picture);
    draw();
    runMainLoop();
    listener.registerListener(control.get());
    for (const char* name: {"two.xopp", "slides.pdf", "page.xopt", "photo.png"}) {
        SCOPED_TRACE(name);
        control->getDocumentOpener().openFile(dir / name);
        ASSERT_NE(question("not saved yet"), nullptr);
        answer(question("not saved yet"), CANCEL);
        EXPECT_EQ(listener.heard, 0);
        listener.heard = 0;
    }
    listener.unregisterListener();
}

/// The question about the version may stay open for long: the user draws, and a job starts
TEST_F(FileQuestionsGtk, whatWasDrawnDuringTheQuestionAboutTheVersionIsAskedAbout) {
    writeText(dir / "new.xoj", notebook("999", PLAIN));
    using Open = std::function<void(DocumentOpener&, std::function<void(bool)>)>;
    const std::pair<const char*, Open> ways[] = {
            {"restored",
             [&](auto& o, auto cb) {
                 o.openRestoredWork(dir / "new.xoj", {},
                                    [cb](auto outcome) { cb(outcome == DocumentOpener::Outcome::OPENED); });
             }},
            {"asked for", [&](auto& o, auto cb) { o.openFile(dir / "new.xoj", cb); }},
            {"by force", [&](auto& o, auto cb) { o.openFile(dir / "new.xoj", cb, -1, true); }},
            {"at the start",
             [&](auto& o, auto cb) { o.openFileWithoutSavingTheCurrentDocument(dir / "new.xoj", false, -1, cb); }}};
    for (const auto& [name, openIt]: ways) {
        SCOPED_TRACE(name);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
        const auto result = makeResult();
        openIt(control->getDocumentOpener(), into(result));
        ASSERT_NE(question("File version mismatch"), nullptr);
        draw();
        control->block("a job");
        answer(question("File version mismatch"), "1");
        EXPECT_FALSE(result->has_value()) << "the job reads the document";
        EXPECT_EQ(strokeCount(), 1U);
        control->unblock("a job");
        ASSERT_TRUE(waitFor([&] { return question("not saved yet") != nullptr || result->has_value(); }));
        ASSERT_NE(question("not saved yet"), nullptr);
        answer(question("not saved yet"), CANCEL);
        EXPECT_EQ(*result, false);
        EXPECT_EQ(strokeCount(), 1U);
        closeQuestions();
    }
}

/// Its answer would mean nothing any more
TEST_F(FileQuestionsGtk, theQuestionAboutTheVersionGoesWithItsOpening) {
    writeText(dir / "new.xoj", notebook("999", PLAIN));
    const auto result = makeResult();
    control->getDocumentOpener().openFile(dir / "new.xoj", into(result));
    ASSERT_NE(question("File version mismatch"), nullptr);
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*result, false);
    runMainLoop();
    EXPECT_TRUE(questions().empty());
}

TEST_F(SlowImport, duringAJobTheNewestOpeningCounts) {
    writeNotebook(dir / "two.xopp", 2);
    for (const bool isReadBefore: {false, true}) {
        SCOPED_TRACE(isReadBefore);
        const auto first = open(file);
        control->block("a job");
        if (isReadBefore) {
            format->finish(5, file);
        }
        const auto second = open(dir / "two.xopp");
        if (format->isReading()) {
            format->finish(5, file);
        }
        control->unblock("a job");
        ASSERT_TRUE(waitFor([&] { return first->has_value() && second->has_value(); }));
        runMainLoop();
        EXPECT_EQ(*first, false);
        EXPECT_EQ(*second, true);
        EXPECT_EQ(openFile(), dir / "two.xopp");
        EXPECT_EQ(pageCount(), 2U);
    }
}

/// Formats which do not do what they should when they are cancelled
TEST_F(SlowImport, whatAFormatDoesAtItsEndDoesNotHoldOrReplaceTheNotebook) {
    draw();
    format->answersCancel = false;
    const auto silent = open(file);
    registration.reset();
    EXPECT_EQ(*silent, false);
    expectTheOpenNotebookWithItsChanges();

    registration = control->getImportFormats().add(format);
    format->notebookAtCancel = true;
    const auto late = open(file);
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*late, false);
    EXPECT_TRUE(questions().empty());
    expectTheOpenNotebookWithItsChanges();
}

// --- openings which meet an export: each of them asks, and never both at a time

using xoj::exporting::ExportOutcome;

constexpr const char* KEEP_OPEN = "-6";
constexpr const char* CLOSE_WHEN_DONE = "1";
constexpr const char* CANCEL_EXPORT = "2";

class OpeningDuringExport: public SlowImport {
protected:
    void TearDown() override {
        if (exported) {
            exported->end(ExportOutcome::Cancelled);
            runMainLoop();
            exported.reset();
        }
        SlowImport::TearDown();
    }
    void startExport() {
        exported = xoj::test::HeldExport::begin(control.get(), dir / "out.txt");
        ASSERT_TRUE(control->getExports().isRunning());
    }
    bool isExporting() { return control->getExports().isRunning(); }
    static void expectOnly(const char* text) {
        EXPECT_TRUE(waitFor([&] { return question(text) != nullptr; })) << text;
        EXPECT_EQ(questions().size(), 1U);
    }
    /// Answers the question about the export. Afterwards the export has ended, unless it was "Keep Open"
    void answerExport(const char* response) {
        ASSERT_NO_FATAL_FAILURE(answer(question(STILL_WRITTEN), response));
        EXPECT_EQ(isExporting(), response != std::string_view(CANCEL_EXPORT));
        if (response == std::string_view(CLOSE_WHEN_DONE)) {
            EXPECT_TRUE(questions().empty());
            exported->end(ExportOutcome::Done);
        }
        runMainLoop(100);
    }

    static constexpr const char* STILL_WRITTEN = "is still being written";
    std::shared_ptr<xoj::test::HeldExport> exported;
};

class OpeningDuringExportAnswers: public OpeningDuringExport, public ::testing::WithParamInterface<const char*> {};

TEST_P(OpeningDuringExportAnswers, aNotebookIsReadOnceTheExportHasEnded) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    startExport();
    const auto result = open(dir / "two.xopp");
    expectOnly(STILL_WRITTEN);
    EXPECT_FALSE(*result);

    answerExport(GetParam());
    if (GetParam() == std::string_view(KEEP_OPEN)) {
        EXPECT_EQ(*result, false);
        exported->end(ExportOutcome::Done);
        runMainLoop(100);
        EXPECT_TRUE(questions().empty());
        expectTheOpenNotebookWithItsChanges();
        return;
    }
    EXPECT_FALSE(*result);
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_TRUE(waitFor([&] { return *result == true; }));
    EXPECT_EQ(openFile(), dir / "two.xopp");
}

TEST_P(OpeningDuringExportAnswers, aSlowImportBeginsOnceTheExportHasEnded) {
    draw();
    startExport();
    const auto result = open(file);
    expectOnly(STILL_WRITTEN);
    EXPECT_TRUE(format->started.empty());

    answerExport(GetParam());
    if (GetParam() == std::string_view(KEEP_OPEN)) {
        EXPECT_EQ(*result, false);
        exported->end(ExportOutcome::Done);
        runMainLoop(100);
        EXPECT_TRUE(format->started.empty());
        expectTheOpenNotebookWithItsChanges();
        return;
    }
    ASSERT_TRUE(waitFor([&] { return format->isReading(); }));
    EXPECT_TRUE(questions().empty());
    format->finish(3, file);
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_TRUE(waitFor([&] { return *result == true; }));
    EXPECT_EQ(pageCount(), 3U);
}

TEST_P(OpeningDuringExportAnswers, anImportWhichEndsDuringTheExportWaits) {
    for (const bool isAskedBefore: {false, true}) {
        SCOPED_TRACE(isAskedBefore);
        draw();
        const size_t pages = pageCount();
        const auto result = open(file);
        ASSERT_TRUE(waitFor([&] { return format->isReading(); }));
        startExport();
        const auto closed = makeResult();
        if (isAskedBefore) {
            control->getDocumentCloser().close(into(closed));
            expectOnly(STILL_WRITTEN);
        }
        format->finish(3, file);
        runMainLoop();
        expectOnly(STILL_WRITTEN);
        EXPECT_FALSE(*result);
        EXPECT_EQ(pageCount(), pages);

        answerExport(GetParam());
        if (GetParam() == std::string_view(KEEP_OPEN)) {
            EXPECT_EQ(*result, false);
            EXPECT_EQ(*closed, isAskedBefore ? std::optional(false) : std::nullopt);
            exported->end(ExportOutcome::Done);
            runMainLoop(100);
            EXPECT_TRUE(questions().empty());
            expectTheOpenNotebookWithItsChanges();
            continue;
        }
        EXPECT_TRUE(waitFor([&] { return question("not saved yet") && closed->has_value() == isAskedBefore; }));
        expectOnly("not saved yet");
        EXPECT_EQ(*closed, isAskedBefore ? std::optional(false) : std::nullopt) << "the newer one asks";
        answer(question("not saved yet"), DISCARD);
        EXPECT_TRUE(waitFor([&] { return *result == true; }));
        EXPECT_EQ(pageCount(), 3U);
        EXPECT_TRUE(questions().empty());
    }
}

INSTANTIATE_TEST_SUITE_P(Answers, OpeningDuringExportAnswers,
                         ::testing::Values(KEEP_OPEN, CLOSE_WHEN_DONE, CANCEL_EXPORT), [](const auto& info) {
                             return std::string(info.param == std::string_view(KEEP_OPEN)       ? "keepOpen" :
                                                info.param == std::string_view(CLOSE_WHEN_DONE) ? "closeWhenDone" :
                                                                                                  "cancelExport");
                         });

TEST_F(OpeningDuringExport, theNewestOpeningCountsAndThereIsOneQuestion) {
    writeNotebook(dir / "two.xopp", 2);
    startExport();
    const auto first = open(file);
    const auto second = open(dir / "two.xopp");
    EXPECT_EQ(*first, false);
    EXPECT_FALSE(*second);
    expectOnly(STILL_WRITTEN);
    exported->end(ExportOutcome::Done);  // While the question is open: it goes
    EXPECT_TRUE(waitFor([&] { return *second == true; }));
    EXPECT_TRUE(questions().empty());
    EXPECT_TRUE(format->started.empty());
    EXPECT_EQ(openFile(), dir / "two.xopp");
}

TEST_F(OpeningDuringExport, aFailedExportKeepsTheNotebookForItsMessage) {
    draw();
    const auto result = open(file);
    startExport();
    format->finish(3, file);
    exported->end(ExportOutcome::Failed, "The disk is full");
    EXPECT_EQ(*result, false);
    runMainLoop(100);
    EXPECT_EQ(questions().size(), 1U);
    EXPECT_EQ(question(STILL_WRITTEN), nullptr);
    expectTheOpenNotebookWithItsChanges();
}

/// A plugin may start one at any time
TEST_F(OpeningDuringExport, anAnswerWaitsForAnExportWhichStartedMeanwhile) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    const auto result = open(dir / "two.xopp");
    ASSERT_NE(question("not saved yet"), nullptr);
    startExport();
    answer(question("not saved yet"), DISCARD);
    expectOnly(STILL_WRITTEN);
    EXPECT_FALSE(*result);
    EXPECT_EQ(pageCount(), 1U);
    answerExport(CLOSE_WHEN_DONE);
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_TRUE(waitFor([&] { return *result == true; }));
    EXPECT_EQ(openFile(), dir / "two.xopp");
}

TEST_F(OpeningDuringExport, quittingDuringBothAsksAboutTheExportOnly) {
    draw();
    const auto result = open(file);
    startExport();
    control->quit();
    EXPECT_EQ(*result, false);
    EXPECT_EQ(format->cancelled, 1);
    expectOnly(STILL_WRITTEN);
    answerExport(KEEP_OPEN);
    EXPECT_TRUE(isExporting());
    expectTheOpenNotebookWithItsChanges();

    const auto again = open(file);
    expectOnly(STILL_WRITTEN);
    answerExport(CLOSE_WHEN_DONE);
    ASSERT_TRUE(waitFor([&] { return format->isReading(); }));
    format->finish(3, file);
    answer(question("not saved yet"), DISCARD);
    EXPECT_TRUE(waitFor([&] { return *again == true; }));
}

// --- one request to close the document at a time: the newest one, whatever the one before is at

class NewestRequest: public OpeningDuringExport {
protected:
    bool isWindowShown() { return gtk_widget_get_visible(GTK_WIDGET(control->getGtkWindow())); }
    /// A notebook with changes, and another file which is to take its place: "Save" was clicked, and the save runs
    Result openAndSave(const fs::path& path) {
        writeNotebook(dir / "own.xopp", 1);
        EXPECT_EQ(*open(dir / "own.xopp"), true);
        draw();
        const auto result = open(path);
        holdWorker();
        EXPECT_NO_FATAL_FAILURE(answer(question("not saved yet"), SAVE));
        EXPECT_TRUE(control->isBlocked());
        return result;
    }
    /// Exporting over `target` asks first. The export begins with replaceByTheExport()
    void askToExportOver(const fs::path& target) {
        writeText(target, "of before");
        edit([&] { control->getDocument()->setMadeFrom(target); });
        exported = std::make_shared<xoj::test::HeldExport>();
        exportRegistration.reset();  // Two formats cannot have the same id
        exportRegistration = control->getExports().getFormats().add(exported);
        control->getExports().askAndStart(target, xoj::test::exportParameters(control.get(), "test/held"));
        ASSERT_TRUE(waitFor([] { return question("Replace the original file?") != nullptr; }));
    }
    void replaceByTheExport() {
        ASSERT_NO_FATAL_FAILURE(
                answer(question("Replace the original file?"), std::to_string(GTK_RESPONSE_OK).c_str()));
        ASSERT_TRUE(isExporting());
    }
    void TearDown() override {
        if (exported) {
            exported->end(ExportOutcome::Cancelled);
        }
        exportRegistration.reset();
        OpeningDuringExport::TearDown();
    }
    xoj::util::Registration exportRegistration;

    /// The program is asked to end, and asks back
    void expectThatQuitAsks() {
        control->quit();
        runMainLoop();
        expectOnly("not saved yet");
        ASSERT_NO_FATAL_FAILURE(answer(question("not saved yet"), CANCEL));
    }
};

TEST_F(NewestRequest, anOpeningOutlivesTheSaveOfTheOneBefore) {
    writeNotebook(dir / "two.xopp", 2);
    writeNotebook(dir / "three.xopp", 3);
    const auto first = openAndSave(dir / "two.xopp");
    draw();
    const auto second = open(dir / "three.xopp");
    EXPECT_EQ(*first, false);
    letWorkerGo();
    ASSERT_TRUE(waitFor([&] { return question("not saved yet") != nullptr; }));
    runMainLoop(100);
    expectOnly("not saved yet");
    EXPECT_FALSE(second->has_value());
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*second, true);
    EXPECT_EQ(openFile(), dir / "three.xopp");
    EXPECT_TRUE(questions().empty());
}

TEST_F(NewestRequest, theEndOfTheProgramOutlivesTheSaveOfAnOpening) {
    writeNotebook(dir / "two.xopp", 2);
    const auto first = openAndSave(dir / "two.xopp");
    draw();
    control->quit();
    EXPECT_EQ(*first, false);
    letWorkerGo();
    ASSERT_TRUE(waitFor([&] { return question("not saved yet") != nullptr; }));
    runMainLoop(100);
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_FALSE(isWindowShown());
    EXPECT_EQ(pageCount(), 0U);
}

TEST_F(NewestRequest, anOpeningWhichIsCancelledDuringAnExportAsksNothingLater) {
    writeNotebook(dir / "two.xopp", 2);
    const auto other = std::make_shared<xoj::test::MadeUpFormat>("other");
    const auto otherRegistration = control->getImportFormats().add(other);
    draw();
    const auto openDuringExport = [&] {
        const auto result = open(dir / "two.xopp");
        expectOnly("not saved yet");
        startExport();
        answer(question("not saved yet"), DISCARD);
        expectOnly(STILL_WRITTEN);
        return result;
    };
    const auto cancelled = openDuringExport();
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*cancelled, false);
    runMainLoop();
    EXPECT_TRUE(questions().empty()) << "nobody waits for the export any more";
    exported->end(ExportOutcome::Done);
    runMainLoop(150);
    EXPECT_TRUE(questions().empty());

    const auto overtaken = openDuringExport();
    const auto newer = open(file);
    EXPECT_EQ(*overtaken, false);
    exported->end(ExportOutcome::Done);
    runMainLoop(150);
    expectOnly("Open lab.md with");
    expectTheOpenNotebookWithItsChanges();
}

TEST_F(NewestRequest, anOpeningTakesTheQuestionOfWhatWouldCloseTheNotebook) {
    writeText(dir / "new.xoj", notebook("999", PLAIN));
    writeText(dir / "both.txt", "two formats take it");
    std::vector<xoj::util::Registration> both;
    for (const char* id: {"one", "two"}) {
        both.push_back(control->getImportFormats().add(
                std::make_shared<xoj::test::MadeUpFormat>(id, std::vector<std::string>{"txt"})));
    }
    draw();
    for (const bool isQuit: {false, true}) {
        for (const auto& [name, asked]: {std::pair("new.xoj", "File version mismatch"),
                                         std::pair("both.txt", "Open both.txt with"), std::pair("lab.md", "")}) {
            SCOPED_TRACE(name);
            if (isQuit) {
                control->quit();
            } else {
                control->getDocumentOpener().newFile();
            }
            ASSERT_NE(question("not saved yet"), nullptr);
            const auto result = open(dir / name);
            runMainLoop();
            if (*asked) {
                expectOnly(asked);
            } else {
                EXPECT_TRUE(questions().empty());
                EXPECT_TRUE(format->isReading());
            }
            control->getDocumentOpener().cancelImport();
            runMainLoop();
            EXPECT_EQ(*result, false);
            expectTheOpenNotebookWithItsChanges();
            expectThatQuitAsks();
        }
    }
}

TEST_F(NewestRequest, anOpeningDuringAnExportCallsOffTheEndOfTheProgram) {
    writeNotebook(dir / "two.xopp", 2);
    startExport();
    control->quit();
    expectOnly(STILL_WRITTEN);
    const auto result = open(dir / "two.xopp");
    runMainLoop();
    expectOnly(STILL_WRITTEN);
    exported->end(ExportOutcome::Done);
    EXPECT_TRUE(waitFor([&] { return *result == true; }));
    runMainLoop(100);
    EXPECT_TRUE(isWindowShown());
    EXPECT_EQ(openFile(), dir / "two.xopp");
    draw();
    expectThatQuitAsks();
}

TEST_F(NewestRequest, nothingIsOpenedOnceTheProgramEnds) {
    writeNotebook(dir / "two.xopp", 2);
    control->quit();
    runMainLoop();
    ASSERT_FALSE(isWindowShown());
    const auto results = {open(dir / "two.xopp"), open(file)};
    control->getDocumentOpener().newFile();
    const auto byStart = makeResult();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, into(byStart));
    runMainLoop();
    for (const auto& result: results) {
        EXPECT_EQ(*result, false);
    }
    EXPECT_EQ(*byStart, false);
    EXPECT_TRUE(format->started.empty());
    EXPECT_EQ(pageCount(), 0U);
}

/// Its question was open already, and is answered while the save runs
TEST_F(NewestRequest, aSaveDoesNotCloseWhatAnExportReads) {
    writeNotebook(dir / "own.xopp", 1);
    writeNotebook(dir / "two.xopp", 2);
    writeText(dir / "existing.txt", "of before");
    for (const bool isQuit: {false, true}) {
        SCOPED_TRACE(isQuit);
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        draw();
        edit([&] { control->getDocument()->setMadeFrom(dir / "existing.txt"); });
        exported = std::make_shared<xoj::test::HeldExport>();
        const auto exportRegistration = control->getExports().getFormats().add(exported);
        control->getExports().askAndStart(dir / "existing.txt",
                                          xoj::test::exportParameters(control.get(), "test/held"));
        ASSERT_TRUE(waitFor([] { return question("Replace the original file?") != nullptr; }));

        const auto result = makeResult();
        if (isQuit) {
            control->quit();
        } else {
            control->getDocumentOpener().openFile(dir / "two.xopp", into(result));
        }
        holdWorker();
        answer(question("not saved yet"), SAVE);
        answer(question("Replace the original file?"), std::to_string(GTK_RESPONSE_OK).c_str());
        ASSERT_TRUE(isExporting());

        letWorkerGo();
        expectOnly(STILL_WRITTEN);
        EXPECT_TRUE(isExporting());
        EXPECT_FALSE(result->has_value());
        EXPECT_TRUE(isWindowShown());
        EXPECT_EQ(openFile(), dir / "own.xopp");

        exported->end(ExportOutcome::Done);
        if (isQuit) {
            EXPECT_TRUE(waitFor([&] { return !isWindowShown(); }));
        } else {
            EXPECT_TRUE(waitFor([&] { return *result == true; }));
            EXPECT_EQ(openFile(), dir / "two.xopp");
        }
        EXPECT_TRUE(questions().empty());
    }
}

/// The user goes on working after "Close When Done". What came after the question is asked about, unless it was saved
TEST_F(NewestRequest, workAfterCloseWhenDoneIsNotLost) {
    for (const bool isSaved: {false, true}) {
        SCOPED_TRACE(isSaved);
        writeNotebook(dir / "own.xopp", 1);
        writeNotebook(dir / "two.xopp", 2);
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        startExport();
        const auto result = open(dir / "two.xopp");
        expectOnly(STILL_WRITTEN);
        answer(question(STILL_WRITTEN), CLOSE_WHEN_DONE);
        EXPECT_TRUE(questions().empty());
        EXPECT_FALSE(control->isBlocked());

        draw();
        const size_t strokes = strokeCount();
        if (isSaved) {
            bool done = false;
            control->getDocumentSaver().save([&](bool ok) { done = ok; });
            EXPECT_TRUE(waitFor([&] { return done; }));
        }
        runMainLoop(100);
        EXPECT_TRUE(questions().empty());
        EXPECT_FALSE(result->has_value()) << "the end of the save is not the end of the export";
        EXPECT_EQ(openFile(), dir / "own.xopp");
        EXPECT_TRUE(isExporting());

        exported->end(ExportOutcome::Done);
        if (!isSaved) {
            expectOnly("not saved yet");
            EXPECT_EQ(strokeCount(), strokes);
            answer(question("not saved yet"), SAVE);
        }
        EXPECT_TRUE(waitFor([&] { return *result == true; }));
        EXPECT_TRUE(questions().empty());
        EXPECT_EQ(openFile(), dir / "two.xopp");
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        EXPECT_EQ(strokeCount(), strokes) << "in the file";
    }
}

/// The pen is on the page, or a dialog with something typed is open, when "Close When Done" comes true: nothing of that
/// is in the history yet
TEST_F(NewestRequest, whatIsUnderWayWhenTheExportEndsIsNotLost) {
    writeNotebook(dir / "two.xopp", 2);
    for (const char* what: {"stroke", "spline", "dialog"}) {
        SCOPED_TRACE(what);
        writeNotebook(dir / "own.xopp", 1);
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        startExport();
        const auto result = open(dir / "two.xopp");
        answer(question(STILL_WRITTEN), CLOSE_WHEN_DONE);

        const bool isDialog = what == std::string_view("dialog");
        GtkWidget* dialog = nullptr;
        XojPageView* view = window->getXournal()->getViewFor(0);
        ASSERT_NE(view, nullptr);
        PositionInputData at{};
        at.pressure = Point::NO_PRESSURE;
        at.deviceId = DeviceId(gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
        const auto to = [&](double x, double y) {
            at.x = x;
            at.y = y;
            return at;
        };
        if (isDialog) {  // As the one for a formula, see PopupWindowWrapper
            dialog = gtk_window_new();
            gtk_window_set_transient_for(GTK_WINDOW(dialog), control->getGtkWindow());
            gtk_window_set_modal(GTK_WINDOW(dialog), true);
            gtk_window_present(GTK_WINDOW(dialog));
        } else {
            const bool isSpline = what == std::string_view("spline");
            control->getActionDatabase()->fireChangeActionState(Action::SELECT_TOOL, TOOL_PEN);
            control->getToolController().setToolDrawingType(isSpline ? DRAWING_TYPE_SPLINE : DRAWING_TYPE_DEFAULT);
            view->onButtonPressEvent(to(40, 40));
            view->onMotionNotifyEvent(to(80, 60));
            if (isSpline) {
                view->onButtonReleaseEvent(to(80, 60));
                view->onButtonPressEvent(to(120, 90));
                view->onButtonReleaseEvent(to(120, 90));
            }
        }
        exported->end(ExportOutcome::Done);
        runMainLoop(300);
        EXPECT_FALSE(result->has_value()) << "the notebook is closed while the user is at work";
        EXPECT_EQ(openFile(), dir / "own.xopp");
        if (HasFailure()) {
            if (dialog) {
                gtk_window_destroy(GTK_WINDOW(dialog));
            }
            continue;
        }
        if (isDialog) {
            draw();  // What the dialog was for
            gtk_window_destroy(GTK_WINDOW(dialog));
        } else if (what == std::string_view("stroke")) {
            view->onMotionNotifyEvent(to(150, 100));
            view->onButtonReleaseEvent(to(150, 100));
        } else {
            window->getXournal()->endSplineAllPages();
            control->getToolController().setToolDrawingType(DRAWING_TYPE_DEFAULT);
        }
        expectOnly("not saved yet");
        EXPECT_EQ(strokeCount(), 1U);
        answer(question("not saved yet"), SAVE);
        EXPECT_TRUE(waitFor([&] { return *result == true; }));
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        EXPECT_EQ(strokeCount(), 1U) << "in the file";
    }
}

TEST_F(NewestRequest, anOldFileChooserDoesNotHoldTheEndOfTheProgram) {
    writeNotebook(dir / "two.xopp", 2);
    draw();
    control->quit();
    answer(question("not saved yet"), SAVE);
    ASSERT_TRUE(waitFor([] { return !choosers().empty(); }));
    const auto result = open(dir / "two.xopp");
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(*result, true);
    draw();
    expectThatQuitAsks();
    // and its answer means nothing any more
    closeQuestions();
    EXPECT_EQ(openFile(), dir / "two.xopp");
    EXPECT_EQ(strokeCount(), 1U);
    expectThatQuitAsks();
}

TEST_F(NewestRequest, askingAgainForTheEndOfTheProgramAddsNoQuestion) {
    draw();
    control->quit();
    expectOnly("not saved yet");
    startExport();
    control->quit();
    runMainLoop();
    expectOnly("not saved yet");
}

TEST_F(NewestRequest, askingAgainForTheEndDuringAnExportAsksAgain) {
    startExport();
    control->quit();
    ASSERT_NO_FATAL_FAILURE(answer(question(STILL_WRITTEN), CLOSE_WHEN_DONE));
    runMainLoop();
    ASSERT_TRUE(questions().empty());
    control->quit();
    expectOnly(STILL_WRITTEN);
    ASSERT_NO_FATAL_FAILURE(answer(question(STILL_WRITTEN), KEEP_OPEN));
    exported->end(ExportOutcome::Done);
    runMainLoop(100);
    EXPECT_TRUE(isWindowShown());
    EXPECT_EQ(pageCount(), 1U);
}

/// The notebook is empty by then
TEST_F(NewestRequest, askingAgainAfterTheEndLeavesTheEmergencySave) {
    const fs::path emergency = Util::getConfigFile("emergencysave.xopp");
    writeText(emergency, "the only copy");
    control->quit();
    runMainLoop();
    ASSERT_FALSE(isWindowShown());
    control->quit(false);
    runMainLoop();
    EXPECT_EQ(Util::readString(emergency), "the only copy");
    fs::remove(emergency);
}

/// Between the end of the save and what is to follow
TEST_F(NewestRequest, anExportWhichFailsRightAfterTheSaveKeepsTheNotebook) {
    writeNotebook(dir / "own.xopp", 1);
    writeNotebook(dir / "two.xopp", 2);
    for (const bool isQuit: {false, true}) {
        SCOPED_TRACE(isQuit);
        ASSERT_EQ(*open(dir / "own.xopp"), true);
        draw();
        ASSERT_NO_FATAL_FAILURE(askToExportOver(dir / "existing.txt"));
        const auto result = makeResult();
        if (isQuit) {
            control->quit();
        } else {
            control->getDocumentOpener().openFile(dir / "two.xopp", into(result));
        }
        holdWorker();
        answer(question("not saved yet"), SAVE);
        ASSERT_NO_FATAL_FAILURE(replaceByTheExport());

        // The title changes when the save is done, before the closer hears of it
        struct Fail {
            std::shared_ptr<xoj::test::HeldExport> exported;
            bool isPosted = false;
        } fail{exported};
        const gulong handler = g_signal_connect(control->getGtkWindow(), "notify::title",
                                                G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
                                                    auto* fail = static_cast<Fail*>(data);
                                                    if (!std::exchange(fail->isPosted, true)) {
                                                        Util::execInUiThread([exported = fail->exported] {
                                                            exported->end(ExportOutcome::Failed, "The disk is full");
                                                        });
                                                    }
                                                }),
                                                &fail);
        letWorkerGo();
        EXPECT_TRUE(waitFor([&] { return !isExporting(); }));
        runMainLoop();
        g_signal_handler_disconnect(control->getGtkWindow(), handler);
        ASSERT_TRUE(fail.isPosted);
        expectOnly("The disk is full");
        EXPECT_TRUE(isWindowShown());
        EXPECT_EQ(openFile(), dir / "own.xopp");
        EXPECT_EQ(*result, isQuit ? std::nullopt : std::optional(false));
        EXPECT_FALSE(control->getUndoRedoHandler()->isChanged()) << "it was saved";
        closeQuestions();
    }
}

TEST_F(NewestRequest, aSaveWhichEndsBadlyTakesTheQuestionAboutTheExportAlong) {
    writeNotebook(dir / "two.xopp", 2);
    writeNotebook(dir / "changed.xopp", 1);
    for (const bool isChangedByOthers: {false, true}) {
        SCOPED_TRACE(isChangedByOthers);
        if (isChangedByOthers) {
            ASSERT_EQ(*open(dir / "changed.xopp"), true);
            writeNotebook(dir / "changed.xopp", 3);
            fs::last_write_time(dir / "changed.xopp",
                                fs::last_write_time(dir / "changed.xopp") + std::chrono::seconds(10));
        } else {
            setFile(dir / "no-such-folder" / "own.xopp");
        }
        draw();
        ASSERT_NO_FATAL_FAILURE(askToExportOver(dir / "existing.txt"));
        holdWorker();
        control->getDocumentSaver().save([](bool) {});
        ASSERT_NO_FATAL_FAILURE(replaceByTheExport());
        const auto result = open(dir / "two.xopp");
        expectOnly(STILL_WRITTEN);
        letWorkerGo();
        EXPECT_TRUE(waitFor([&] { return result->has_value(); }));
        EXPECT_EQ(*result, false);
        runMainLoop();
        EXPECT_EQ(question(STILL_WRITTEN), nullptr);
        EXPECT_EQ(questions().size(), 1U) << "that of the save";
        EXPECT_TRUE(isExporting());
        exported->end(ExportOutcome::Done);
        closeQuestions();
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument({}, false, -1, [](bool) {});
    }
}

/// The main loop has not run in between
TEST_F(NewestRequest, aQuitRightAfterAnOvertakenOneCounts) {
    draw();
    control->quit();
    expectOnly("not saved yet");
    control->getDocumentOpener().openFile(dir / "missing.xopp", [this](bool) { control->quit(); });
    runMainLoop();
    ASSERT_NE(question("not saved yet"), nullptr);
    answer(question("not saved yet"), CANCEL);
    closeQuestions();

    writeNotebook(dir / "two.xopp", 2);
    startExport();
    control->quit();
    const auto opened = open(dir / "two.xopp");
    control->quit(false);
    runMainLoop();
    EXPECT_EQ(*opened, false);
    expectOnly(STILL_WRITTEN);
    exported->end(ExportOutcome::Done);
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_FALSE(isWindowShown());
    EXPECT_EQ(pageCount(), 0U);
}

/// The system does not take "Cancel" for an answer
TEST_F(NewestRequest, theSystemTakesThePlaceOfAQuitWithCancel) {
    draw();
    control->quit();
    expectOnly("not saved yet");
    control->quit(false);
    runMainLoop();
    expectOnly("not saved yet");
    EXPECT_FALSE(adw_message_dialog_has_response(ADW_MESSAGE_DIALOG(question("not saved yet")), CANCEL));
    GtkWindow* asked = question("not saved yet");
    control->quit();
    control->quit(false);
    runMainLoop();
    expectOnly("not saved yet");
    EXPECT_EQ(question("not saved yet"), asked) << "the same one";
    answer(asked, DISCARD);
    EXPECT_FALSE(isWindowShown());
}

TEST_F(NewestRequest, theSystemWaitsForAnExportAndOffersNothingElse) {
    writeNotebook(dir / "two.xopp", 2);
    startExport();
    control->quit();
    expectOnly(STILL_WRITTEN);
    EXPECT_TRUE(adw_message_dialog_has_response(ADW_MESSAGE_DIALOG(question(STILL_WRITTEN)), KEEP_OPEN));
    control->quit(false);
    runMainLoop();
    expectOnly(STILL_WRITTEN);
    auto* asked = ADW_MESSAGE_DIALOG(question(STILL_WRITTEN));
    EXPECT_FALSE(adw_message_dialog_has_response(asked, KEEP_OPEN));
    EXPECT_STREQ(adw_message_dialog_get_default_response(asked), CLOSE_WHEN_DONE);
    answer(question(STILL_WRITTEN), CLOSE_WHEN_DONE);
    EXPECT_EQ(*open(dir / "two.xopp"), false);
    EXPECT_TRUE(isWindowShown());
    exported->end(ExportOutcome::Done);
    EXPECT_TRUE(waitFor([&] { return !isWindowShown(); }));
    EXPECT_EQ(pageCount(), 0U);
}

/// Who hears of the end of the import opens something else
TEST_F(NewestRequest, whatBeginsAtTheEndOfAnImportIsTheNewest) {
    writeText(dir / "new.xoj", notebook("999", PLAIN));
    draw();
    const auto openBoth = [this] {
        control->getDocumentOpener().openFile(file,
                                              [this](bool) { control->getDocumentOpener().openFile(dir / "new.xoj"); });
        ASSERT_TRUE(format->isReading());
    };
    for (const bool isQuit: {false, true}) {
        SCOPED_TRACE(isQuit);
        ASSERT_NO_FATAL_FAILURE(openBoth());
        if (isQuit) {
            control->quit();
        } else {
            control->getDocumentOpener().newFile();
        }
        runMainLoop();
        expectOnly("File version mismatch");
        control->getDocumentOpener().cancelImport();
        runMainLoop();
        expectTheOpenNotebookWithItsChanges();
        expectThatQuitAsks();
    }
    // But for the system
    ASSERT_NO_FATAL_FAILURE(openBoth());
    control->quit(false);
    runMainLoop();
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_FALSE(isWindowShown());
    EXPECT_EQ(pageCount(), 0U);
}

/// A fault of the format
TEST_F(NewestRequest, whatAFormatDeliversWhenItsPluginIsSwitchedOffIsNotOpened) {
    format->notebookAtCancel = true;
    draw();
    const auto result = open(file);
    registration.reset();
    runMainLoop();
    EXPECT_EQ(*result, false);
    EXPECT_EQ(format->cancelled, 1);
    EXPECT_TRUE(questions().empty());
    expectTheOpenNotebookWithItsChanges();
}

// --- restoring work which something else meets

class RestoreMeetsOthers: public NewestRequest {
protected:
    void SetUp() override {
        NewestRequest::SetUp();
        if (window) {
            writeText(dir / "new.xoj", notebook("999", PLAIN));
        }
    }
    void leaveBehind(const std::string& name) {
        AutosaveRecord record(records);
        ASSERT_TRUE(record.write({dir / ("." + name + ".autosave.xopp"), dir / (name + ".xopp")}));
    }
    size_t leftovers() { return WorkRecovery::findAutosaves(AutosaveRecord::claimLeftovers(records)).size(); }
    static constexpr const char* RESTORE_QUESTION = "Restore autosaved work?";
    static constexpr const char* RESTORE = "2";
};

TEST_F(RestoreMeetsOthers, restoringWhichIsCancelledDoesNotAskAboutTheNext) {
    writeNotebook(dir / "two.xopp", 2);
    writeText(dir / ".first.autosave.xopp", notebook("999", PLAIN));
    writeNotebook(dir / ".second.autosave.xopp", 3);
    fs::last_write_time(dir / ".first.autosave.xopp",
                        fs::last_write_time(dir / ".second.autosave.xopp") + std::chrono::seconds(20));
    leaveBehind("first");
    leaveBehind("second");
    draw();
    const std::pair<const char*, std::function<void()>> ways[] = {
            {"another file", [this] { open(dir / "two.xopp"); }},
            {"a new one", [this] { control->getDocumentOpener().newFile(); }},
            {"the end", [this] { control->quit(); }}};
    for (const auto& [name, comeBetween]: ways) {
        SCOPED_TRACE(name);
        control->getWorkRecovery().offerAll();
        expectOnly(RESTORE_QUESTION);
        answer(question(RESTORE_QUESTION), RESTORE);
        expectOnly("not saved yet");
        answer(question("not saved yet"), DISCARD);
        expectOnly("File version mismatch");
        comeBetween();
        runMainLoop(200);
        expectOnly("not saved yet");
        answer(question("not saved yet"), CANCEL);
        EXPECT_TRUE(questions().empty());
        EXPECT_EQ(leftovers(), 2U) << "offered at the next start";
        EXPECT_EQ(strokeCount(), 1U);
    }
}

/// As at the start of the program
TEST_F(RestoreMeetsOthers, workIsOfferedOnceTheFileOfTheStartIsThere) {
    writeNotebook(dir / ".left.autosave.xopp", 2);
    leaveBehind("left");
    control->getDocumentCloser().closeDocument();
    control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(
            dir / "new.xoj", false, -1, [this](bool) { control->getWorkRecovery().offerAll(); });
    runMainLoop(200);
    expectOnly("File version mismatch");
    answer(question("File version mismatch"), "1");
    EXPECT_TRUE(waitFor([] { return question(RESTORE_QUESTION) != nullptr; }));
    expectOnly(RESTORE_QUESTION);
}

TEST_F(RestoreMeetsOthers, nothingIsOfferedOnceTheProgramEnds) {
    writeNotebook(dir / ".left.autosave.xopp", 2);
    leaveBehind("left");
    for (const bool isFoundBefore: {true, false}) {
        if (isFoundBefore) {
            control->getWorkRecovery().offerAll();  // Looks for them in a thread, and tells the main loop
            control->quit();
        } else {
            control->getWorkRecovery().offerAll();
        }
        runMainLoop(300);
        EXPECT_FALSE(isWindowShown());
        EXPECT_TRUE(questions().empty());
    }
}

/// What the end of the import begins is newer
TEST_F(RestoreMeetsOthers, restoringGivesWayToWhatTheEndOfAnImportBegins) {
    writeNotebook(dir / ".left.autosave.xopp", 2);
    leaveBehind("left");
    draw();
    control->getWorkRecovery().offerAll();
    expectOnly(RESTORE_QUESTION);
    control->getDocumentOpener().openFile(file,
                                          [this](bool) { control->getDocumentOpener().openFile(dir / "new.xoj"); });
    answer(question(RESTORE_QUESTION), RESTORE);
    runMainLoop();
    expectOnly("File version mismatch");
    EXPECT_EQ(leftovers(), 1U) << "offered at the next start";
}

/// It is asked about without looking for autosaves first
TEST_F(RestoreMeetsOthers, theEmergencySaveIsOfferedOnceTheFileOfTheStartIsThere) {
    writeNotebook(emergency, 2);
    const auto result = open(dir / "new.xoj");
    control->getWorkRecovery().offerAll();
    runMainLoop(200);
    expectOnly("File version mismatch");
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*result, false);
    expectOnly("Recovery file detected");
}

TEST_F(SlowImport, atTheStartAnOvertakenFileDoesNotMakeANotebook) {
    writeNotebook(dir / "two.xopp", 2);
    control->getDocumentCloser().closeDocument();
    control->block("a job");
    const auto first = makeResult();
    const auto second = makeResult();
    auto& opener = control->getDocumentOpener();
    opener.openFileWithoutSavingTheCurrentDocument(file, false, -1, into(first));
    opener.openFileWithoutSavingTheCurrentDocument(dir / "two.xopp", false, -1, into(second));
    runMainLoop();
    EXPECT_EQ(*first, false);
    EXPECT_EQ(pageCount(), 0U) << "the job holds the document";
    control->unblock("a job");
    EXPECT_TRUE(waitFor([&] { return *second == true; }));
    EXPECT_EQ(openFile(), dir / "two.xopp");
}

/// The autosaves are looked for in a thread
TEST_F(RestoreMeetsOthers, workWhichIsFoundDuringAnOpeningIsOfferedAfterIt) {
    writeNotebook(dir / ".left.autosave.xopp", 2);
    leaveBehind("left");
    control->getWorkRecovery().offerAll();
    const auto result = open(dir / "new.xoj");
    runMainLoop(300);
    expectOnly("File version mismatch");
    control->getDocumentOpener().cancelImport();
    EXPECT_EQ(*result, false);
    expectOnly(RESTORE_QUESTION);
}

TEST_F(RestoreMeetsOthers, restoringTakesThePlaceOfAnImport) {
    writeNotebook(dir / ".left.autosave.xopp", 2);
    leaveBehind("left");
    control->getWorkRecovery().offerAll();
    expectOnly(RESTORE_QUESTION);
    draw();
    const auto result = open(file);
    ASSERT_TRUE(format->isReading());
    answer(question(RESTORE_QUESTION), RESTORE);
    EXPECT_EQ(*result, false);
    EXPECT_FALSE(format->isReading()) << "its end would take the next question away";
    expectOnly("not saved yet");
    answer(question("not saved yet"), DISCARD);
    EXPECT_EQ(pageCount(), 2U);
    EXPECT_EQ(openFile(), dir / "left.xopp");
}

TEST_F(SlowImport, theNameInTheQuestionAboutTheFormatIsNoMarkup) {
    const auto other = std::make_shared<xoj::test::MadeUpFormat>("other");
    const auto otherRegistration = control->getImportFormats().add(other);
    writeText(dir / "a&b.md", "# Lab");
    open(dir / "a&b.md");
    EXPECT_NE(question("Open a&amp;b.md with"), nullptr);
}

// --- what else belongs to opening

TEST_F(FileQuestionsGtk, aFileOfTheCacheIsNotOpened) {
    const fs::path file = Util::getCacheFile("autosaves.xopp");
    writeNotebook(file, 2);
    const auto result = makeResult();
    control->getDocumentOpener().openFile(file, into(result));
    EXPECT_EQ(*result, false);
    EXPECT_NE(question("Do not open Autosave files"), nullptr);
    EXPECT_EQ(pageCount(), 1U);
    fs::remove(file);
}

TEST_F(FileQuestionsGtk, anAutosaveIsOfferedWhenItsNotebookIsOpened) {
    writeNotebook(dir / "left.xopp", 1);
    writeNotebook(dir / ".left.autosave.xopp", 2);
    fs::last_write_time(dir / ".left.autosave.xopp", fs::last_write_time(dir / "left.xopp") + std::chrono::seconds(10));
    {  // Its lock is free afterwards, as after a program which was killed
        AutosaveRecord record(Util::getStateSubfolder("autosaves"));
        ASSERT_TRUE(record.write({dir / ".left.autosave.xopp", dir / "left.xopp"}));
    }
    fs::remove(Util::getConfigFile("emergencysave.xopp"));
    control->getWorkRecovery().offerAll();  // As the start does
    ASSERT_TRUE(waitFor([] { return question("Restore autosaved work?") != nullptr; }));
    answer(question("Restore autosaved work?"), LATER);
    const auto result = makeResult();
    control->getDocumentOpener().openFile(dir / "left.xopp", into(result));
    EXPECT_EQ(*result, true);
    EXPECT_TRUE(waitFor([] { return question("Restore autosaved work?") != nullptr; }));
}

TEST_F(FileQuestionsGtk, theNotebookBesideAPdfIsOpenedOnlyIfTheSettingSaysSo) {
    writePdf(dir / "lecture.pdf", 2);
    writeNotebook(dir / "lecture.xopp", 3);
    for (const bool isWanted: {false, true}) {
        control->getSettings()->setAutoloadPdfXoj(isWanted);
        control->getDocumentOpener().openFile(dir / "lecture.pdf");
        EXPECT_EQ(pageCount(), isWanted ? 3U : 2U);
        EXPECT_EQ(openFile(), isWanted ? dir / "lecture.xopp" : fs::path{});
    }
}

/// The heading of this message is Pango markup
TEST_F(FileQuestionsGtk, theNameOfADamagedFileIsNoMarkup) {
    writeText(dir / "a&b.xopp", "no notebook");
    control->getDocumentOpener().openFile(dir / "a&b.xopp");
    EXPECT_NE(question("a&amp;b.xopp"), nullptr);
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
