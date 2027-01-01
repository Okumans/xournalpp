/*
 * Xournal++
 *
 * The export registry of the window and the export which runs: formats which come and go, Cancel, the question when the
 * window is to close, the suggested name and the fields of a format in the export dialog
 *
 * @license GNU GPLv2 or later
 */

#include <csignal>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <adwaita.h>
#include <glib.h>
#include <gtk/gtk.h>
#ifndef _WIN32
#include <sys/resource.h>
#endif

#include "control/commands/CommandRegistry.h"
#include "control/exportformat/ExportFormat.h"
#include "control/exportformat/ExportRunner.h"
#include "control/exportformat/ExportTask.h"
#include "control/files/DocumentCloser.h"
#include "control/jobs/ProgressListener.h"
#include "control/settings/Settings.h"
#include "gui/dialog/ExportDialog.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"
#include "util/PathUtil.h"
#include "util/PopupWindowWrapper.h"

#include "ExportStart.h"
#include "HeldWorker.h"
#include "ToolFixture.h"
#include "WaitFor.h"

namespace {
using xoj::exporting::ExportFormat;
using xoj::exporting::ExportOutcome;
using xoj::exporting::ExportTask;

bool waitFor(const std::function<bool()>& condition) { return xoj::test::waitFor(condition, 20); }

GtkWidget* findWidget(GtkWidget* root, const std::function<bool(GtkWidget*)>& matches) {
    if (!root || matches(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, matches)) {
            return found;
        }
    }
    return nullptr;
}

GtkWidget* byBuildId(GtkWindow* window, const char* id) {
    return findWidget(GTK_WIDGET(window), [id](GtkWidget* w) {
        return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), id) == 0;
    });
}

GtkWindow* findToplevel(const std::function<bool(GtkWidget*)>& matches) {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(w);
        if (matches(w) && gtk_widget_get_visible(w)) {
            return GTK_WINDOW(w);
        }
    }
    return nullptr;
}

AdwMessageDialog* openDialog() {
    GtkWindow* w = findToplevel([](GtkWidget* x) { return ADW_IS_MESSAGE_DIALOG(x); });
    return w ? ADW_MESSAGE_DIALOG(w) : nullptr;
}

/// Plain text of the dialog's heading, decoding Pango markup when enabled
std::string headingOf(AdwMessageDialog* dialog) {
    const char* heading = adw_message_dialog_get_heading(dialog);
    if (!heading) {
        return "";
    }
    if (adw_message_dialog_get_heading_use_markup(dialog)) {
        char* plain = nullptr;
        EXPECT_TRUE(pango_parse_markup(heading, -1, 0, nullptr, &plain, nullptr, nullptr)) << heading;
        if (plain) {
            std::string result(plain);
            g_free(plain);
            return result;
        }
    }
    return heading;
}

/// Heading and body of the open message, which is closed; "" if there is none
std::string takeDialog() {
    AdwMessageDialog* dialog = openDialog();
    if (!dialog) {
        return "";
    }
    const char* body = adw_message_dialog_get_body(dialog);
    std::string text = headingOf(dialog) + "\n" + (body ? body : "");
    gtk_window_destroy(GTK_WINDOW(dialog));
    return text;
}

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

xoj::form::FormField field(const char* kind, const char* id, const char* label) {
    const auto text = [](const char* name, const char* value) {
        return xoj::json::Member{name, xoj::json::Value{std::string(value)}};
    };
    return {xoj::form::readField({text("kind", kind), text("id", id), text("label", label)})};
}

/// As a format of a plugin: works in the main loop, and ends when the test says so
class ScriptedFormat: public ExportFormat {
public:
    explicit ScriptedFormat(std::string id = "test/scripted", std::string name = "Scripted"):
            id(std::move(id)), name(std::move(name)) {}
    const char* getId() const override { return id.c_str(); }
    const char* getName() const override { return name.c_str(); }
    const xoj::FileType& getFileType() const override {
        static constexpr xoj::FileType type = {"txt", "text/plain", "Text files"};
        return type;
    }
    xoj::exporting::ExportCapabilities getCapabilities() const override {
        return {.pageRanges = true, .background = hasBackgroundCapability};
    }
    std::string getDescription() const override { return "Words <only>"; }
    std::vector<xoj::form::FormField> getOptions() const override {
        if (!customOptions.empty()) {
            return customOptions;
        }
        return {field("switch", "line", "A line")};
    }
    bool suggestsUnusedName() const override { return true; }
    std::vector<fs::path> getOutputFiles(const OutputSource& source, const fs::path& target,
                                         const ExportParameters& parameters) const override {
        if (!perPage) {
            return ExportFormat::getOutputFiles(source, target, parameters);
        }
        std::vector<fs::path> out;
        for (size_t i = 1; i <= 2; ++i) {
            fs::path p = target;
            fs::path stem = p.stem();
            stem += "-" + std::to_string(i);
            stem += p.extension();
            p.replace_filename(stem);
            out.push_back(std::move(p));
        }
        return out;
    }
    std::string run(Control*, const OutputSource&, const fs::path&, const ExportParameters&,
                    ProgressListener&) const override {
        return "not used";
    }
    void start(Control&, const std::shared_ptr<ExportTask>& started) const override {
        task = started;
        started->setCancelHandler([this]() {
            ++cancels;
            if (finishOnCancel) {
                task->finish(ExportOutcome::Cancelled);
            }
        });
    }

    std::string id;
    std::string name;
    bool hasBackgroundCapability = false;
    bool perPage = false;
    bool finishOnCancel = true;
    std::vector<xoj::form::FormField> customOptions;
    mutable std::shared_ptr<ExportTask> task;
    mutable int cancels = 0;
};

/// Cancels once so many steps are told
class CancelAfter: public ProgressListener {
public:
    explicit CancelAfter(size_t steps): steps(steps) {}
    void setMaximumState(size_t max) override { maximum = max; }
    void setCurrentState(size_t state) override { told = state; }
    void setCurrentState(size_t state, std::string detail) override {
        told = state;
        lastDetail = std::move(detail);
    }
    bool isCancelled() const override { return told >= steps; }

    size_t steps;
    size_t told = 0;
    size_t maximum = 0;
    std::string lastDetail;
};

class ExportRunnerGtk: public ToolFixture, public ::testing::Test {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        while (takeDialog() != "") {}
        gchar* tmp = g_dir_make_tmp("xoj-runner-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        edit([&](const DocumentWrite& write) {
            while (control->getDocument()->getPageCount() < 3) {
                control->getDocument()->addPage(write, std::make_shared<XojPage>(100.0, 100.0));
            }
        });
    }
    void TearDown() override {
        if (control) {
            if (format->task) {
                format->task->finish(ExportOutcome::Cancelled);
                format->task.reset();
            }
            waitFor([&] { return !control->getExports().isRunning(); });
            while (takeDialog() != "") {}
            registration.reset();
            ToolFixture::tearDown();
        } else {
            registration.reset();
        }
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    xoj::exporting::ExportRunner& exports() { return control->getExports(); }
    void addFormat() { registration = exports().getFormats().add(format); }
    GtkWidget* byId(const char* id) { return GTK_WIDGET(window->get(id)); }
    const char* barText() { return gtk_label_get_text(GTK_LABEL(byId("lbState"))); }

    std::set<std::string> files() const {
        std::set<std::string> names;
        for (const auto& entry: fs::directory_iterator(dir)) {
            names.insert(entry.path().filename().string());
        }
        return names;
    }

    void startScripted(const char* name = "notes.txt") {
        xoj::test::startExport(control.get(), dir / name, xoj::test::exportParameters(control.get(), "test/scripted"));
    }

    fs::path dir;
    std::shared_ptr<ScriptedFormat> format = std::make_shared<ScriptedFormat>();
    xoj::util::Registration registration;
};

TEST_F(ExportRunnerGtk, aFormatIsAddedOnceAndGoesWithItsRegistration) {
    auto& formats = exports().getFormats();
    const size_t builtin = formats.getFormats().size();
    addFormat();
    EXPECT_EQ(formats.getFormats().size(), builtin + 1);
    const auto second = formats.add(std::make_shared<ScriptedFormat>());
    EXPECT_EQ(formats.getFormats().size(), builtin + 1) << "two formats of one id";
    registration.reset();
    EXPECT_EQ(formats.getFormats().size(), builtin);
    EXPECT_EQ(formats.find("test/scripted"), nullptr);
}

TEST_F(ExportRunnerGtk, theBarNamesTheExportShowsProgressTooltipAndCancelsIt) {
    format->finishOnCancel = false;
    addFormat();
    EXPECT_FALSE(gtk_widget_get_visible(byId("btCancelExport")));
    startScripted();
    ASSERT_TRUE(format->task);
    EXPECT_TRUE(exports().isRunning());
    EXPECT_TRUE(control->isBlocked());
    EXPECT_TRUE(gtk_widget_get_visible(byId("btCancelExport")));
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\"");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(byId("lbState")), "Exporting \"notes.txt\"");

    // Progress without a detail string never invents page numbers (S2)
    format->task->setMaximumState(1000);
    format->task->setCurrentState(500);
    pump();
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\"");
    EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(byId("pgState"))), 0.5, 1e-9);

    // Explicit fraction + detail text (as a plugin or built-in page counter gives)
    format->task->setProgress(2.0 / 3.0, "Pictures");
    pump();
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\": Pictures");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(byId("lbState")), "Exporting \"notes.txt\": Pictures");
    EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(byId("pgState"))), 2.0 / 3.0, 1e-9);

    // Unknown fraction pulses the bar while updating the detail
    format->task->setProgress(std::nullopt, "Working");
    pump();
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\": Working");

    // Clicking Cancel says "Cancelling…", returns focus to the canvas when sensitive (K3 / F-4b), and ignores late
    // progress. While Control::block() is active in F-4a, XournalppCursor keeps the canvas insensitive until unblock().
    gtk_widget_set_sensitive(window->getXournal()->getWidget(), true);
    gtk_widget_grab_focus(byId("btCancelExport"));
    g_signal_emit_by_name(byId("btCancelExport"), "clicked");
    EXPECT_EQ(format->cancels, 1);
    EXPECT_FALSE(gtk_widget_get_sensitive(byId("btCancelExport")));
    EXPECT_STREQ(barText(), "Cancelling…");
    EXPECT_STREQ(gtk_widget_get_tooltip_text(byId("lbState")), "Cancelling \"notes.txt\"…");
    EXPECT_EQ(gtk_window_get_focus(GTK_WINDOW(window->getWindow())), window->getXournal()->getWidget());

    format->task->setProgress(0.9, "Late");
    pump();
    EXPECT_STREQ(barText(), "Cancelling…");

    // Focus returns to the canvas after finish() as well (Fault 6), even if moved elsewhere while cancelling
    gtk_window_set_focus(GTK_WINDOW(window->getWindow()), nullptr);
    format->task->finish(ExportOutcome::Cancelled);
    pump();
    EXPECT_FALSE(exports().isRunning());
    EXPECT_FALSE(control->isBlocked());
    EXPECT_FALSE(gtk_widget_get_visible(byId("btCancelExport")));
    EXPECT_EQ(gtk_widget_get_tooltip_text(byId("lbState")), nullptr);
    EXPECT_EQ(gtk_window_get_focus(GTK_WINDOW(window->getWindow())), window->getXournal()->getWidget());
    EXPECT_EQ(openDialog(), nullptr) << "a cancelled export has nothing to tell";
    format->task.reset();

    // The next export has a sensitive Cancel button again
    format->finishOnCancel = true;
    startScripted();
    EXPECT_TRUE(gtk_widget_get_sensitive(byId("btCancelExport")));
    g_signal_emit_by_name(byId("btCancelExport"), "clicked");
    EXPECT_EQ(format->cancels, 2);
}

TEST_F(ExportRunnerGtk, aSecondExportIsRefusedWhileOneRuns) {
    addFormat();
    startScripted();
    xoj::test::startPdfExport(control.get(), dir / "other.pdf");
    EXPECT_NE(takeDialog().find("\"notes.txt\" is still being written. Export again once it is done."),
              std::string::npos);
    EXPECT_TRUE(files().empty());
}

TEST_F(ExportRunnerGtk, aFormatWhichGoesCancelsItsExportFirstAndIsRefusedAfterwards) {
    addFormat();
    startScripted();
    auto later = xoj::test::exportParameters(control.get(), "test/scripted");
    bool thereWhenCancelled = false;
    format->task->setCancelHandler([&]() {
        thereWhenCancelled = exports().getFormats().find("test/scripted") != nullptr;
        format->task->finish(ExportOutcome::Cancelled);
    });
    registration.reset();
    EXPECT_TRUE(thereWhenCancelled);
    EXPECT_FALSE(exports().isRunning());

    format->task.reset();
    xoj::test::startExport(control.get(), dir / "late.txt", std::move(later));
    EXPECT_NE(takeDialog().find("Scripted is not there any more."), std::string::npos);
    EXPECT_FALSE(format->task);
}

TEST_F(ExportRunnerGtk, closingOffersKeepOpenCloseWhenDoneAndCancelExport) {
    addFormat();
    startScripted();
    GtkWindow* mainWin = GTK_WINDOW(window->getWindow());

    // 1. Clicking X opens the question with all three choices
    gtk_window_close(mainWin);
    xoj::test::runMainLoop(50);
    AdwMessageDialog* question = openDialog();
    ASSERT_NE(question, nullptr);
    EXPECT_EQ(headingOf(question), "\"notes.txt\" is still being written");
    EXPECT_STREQ(adw_message_dialog_get_body(question), "The notebook can close when the file is written.");
    EXPECT_STREQ(adw_message_dialog_get_response_label(question, std::to_string(GTK_RESPONSE_CANCEL).c_str()),
                 "Keep Open");
    EXPECT_STREQ(adw_message_dialog_get_response_label(question, "1"), "Close When Done");
    EXPECT_STREQ(adw_message_dialog_get_response_label(question, "2"), "Cancel Export");
    EXPECT_EQ(adw_message_dialog_get_response_appearance(question, "2"), ADW_RESPONSE_DESTRUCTIVE);
    EXPECT_STREQ(adw_message_dialog_get_close_response(question), std::to_string(GTK_RESPONSE_CANCEL).c_str())
            << "Escape must mean Keep Open";

    // 2. Answering "Keep Open" (also what Escape sends) cancels closing and lets the export keep running
    adw_message_dialog_response(question, std::to_string(GTK_RESPONSE_CANCEL).c_str());
    xoj::test::runMainLoop(100);
    EXPECT_EQ(openDialog(), nullptr);
    EXPECT_TRUE(exports().isRunning());
    EXPECT_EQ(format->cancels, 0);
    format->task->finish(ExportOutcome::Done);
    format->task.reset();
    xoj::test::runMainLoop(100);
    EXPECT_EQ(control->getDocument()->getPageCount(), 3U) << "Keep Open closed the notebook";

    // 3. Answering "Close When Done" does NOT cancel the export (Fault 4), and clicking X again asks again (M1)
    startScripted();
    gtk_window_close(mainWin);
    xoj::test::runMainLoop(50);
    ASSERT_NE(openDialog(), nullptr);
    adw_message_dialog_response(openDialog(), "1");  // Close When Done
    xoj::test::runMainLoop(100);
    EXPECT_EQ(openDialog(), nullptr);
    EXPECT_TRUE(exports().isRunning()) << "Close When Done cancelled the export";
    EXPECT_EQ(format->cancels, 0);

    // Second X while close is pending shows the question again, one at a time (M1)
    gtk_window_close(mainWin);
    gtk_window_close(mainWin);
    xoj::test::runMainLoop(100);
    ASSERT_NE(openDialog(), nullptr) << "second close did nothing and said nothing";
    adw_message_dialog_response(openDialog(), "2");  // Cancel Export
    EXPECT_TRUE(waitFor([&] { return control->getDocument()->getPageCount() == 0; }));
    EXPECT_EQ(format->cancels, 1);
    EXPECT_EQ(openDialog(), nullptr);
}

TEST_F(ExportRunnerGtk, closeWhenDoneThenBarCancelClosesTheNotebook) {
    addFormat();
    startScripted();
    int closed = -1;
    control->getDocumentCloser().close([&](bool ok) { closed = ok ? 1 : 0; }, false, true, true);
    ASSERT_NE(openDialog(), nullptr);
    adw_message_dialog_response(openDialog(), "1");  // Close When Done
    xoj::test::runMainLoop(100);
    EXPECT_EQ(closed, -1);
    EXPECT_TRUE(exports().isRunning());

    g_signal_emit_by_name(byId("btCancelExport"), "clicked");
    EXPECT_TRUE(waitFor([&] { return closed == 1; }));
    EXPECT_EQ(format->cancels, 1);
}

TEST_F(ExportRunnerGtk, whatAFailedExportSaysIsShown) {
    addFormat();
    startScripted();
    bool closed = true;
    control->getDocumentCloser().close([&](bool ok) { closed = ok; }, false, true, true);
    format->task->finish(ExportOutcome::Failed, "The words could not be found.");
    EXPECT_FALSE(closed) << "the window stays for the message";
    EXPECT_NE(takeDialog().find("The words could not be found."), std::string::npos);
    pump();
    EXPECT_EQ(openDialog(), nullptr) << "the question about closing stayed behind";
}

TEST_F(ExportRunnerGtk, aLateCancelTellsThatTheFilesWereAlreadyWritten) {
    format->finishOnCancel = false;
    addFormat();

    // Single file
    startScripted("lecture.txt");
    std::ofstream(dir / "lecture.txt") << "new";
    exports().cancel();
    format->task->finish(ExportOutcome::Done);
    pump();
    EXPECT_NE(takeDialog().find("lecture.txt was already written"), std::string::npos);
    format->task.reset();

    // Multiple files
    format->perPage = true;
    startScripted("slides.txt");
    std::ofstream(dir / "slides-1.txt") << "new1";
    std::ofstream(dir / "slides-2.txt") << "new2";
    exports().cancel();
    format->task->finish(ExportOutcome::Done);
    pump();
    EXPECT_NE(takeDialog().find("The files were already written"), std::string::npos);
    format->task.reset();
}

// Every built-in format stops where it can: nothing is replaced, no file is left, and page formats report "page X of Y"
TEST_F(ExportRunnerGtk, aCancelledExportOfABuiltInFormatLeavesTheOldFilesAsTheyWere) {
    for (const auto& builtin: exports().getFormats().getFormats()) {
        for (const PdfExportBackend backend:
             {PdfExportBackend(PdfExportBackend::DEFAULT), PdfExportBackend(PdfExportBackend::CAIRO)}) {
            if (backend == PdfExportBackend(PdfExportBackend::CAIRO) && !builtin->getCapabilities().pdfBackend) {
                continue;
            }
            const bool pages = builtin->getCapabilities().pageRanges;
            // At once, and after the first page (exercises beforeReplace() on XML formats too)
            for (const size_t steps: {size_t(0), size_t(1)}) {
                SCOPED_TRACE(std::string(builtin->getId()) + " after " + std::to_string(steps));
                auto parameters = xoj::test::exportParameters(control.get(), builtin->getId());
                parameters->pdfExportBackend = backend;
                parameters->qualityParameter = {EXPORT_QUALITY_DPI, 20};
                const fs::path target = dir / (std::string("out.") + builtin->getFileType().extension);
                const OutputSource source = control->handToOutput();
                for (const auto& file: builtin->getOutputFiles(source, target, *parameters)) {
                    std::ofstream(file) << "old";
                }
                const auto before = files();
                CancelAfter listener(steps);
                EXPECT_EQ(builtin->run(control.get(), source, target, *parameters, listener), "");
                EXPECT_EQ(files(), before);
                for (const auto& name: before) {
                    EXPECT_EQ(content(dir / name), "old") << name;
                }
                if (steps == 1 && pages) {
                    EXPECT_EQ(listener.told, 1U) << "it went on after it was cancelled";
                    EXPECT_EQ(listener.lastDetail, "page 1 of 3") << "built-in page formats tell the page count";
                }
                for (const auto& name: before) {
                    fs::remove(dir / name);
                }
            }
        }
    }
}

#ifndef _WIN32
TEST_F(ExportRunnerGtk, aCancelledExportWithFullDiskShowsNoErrorAndKeepsOldFiles) {
    auto* previousHandler = std::signal(SIGXFSZ, SIG_IGN);
    rlimit oldLimit{};
    getrlimit(RLIMIT_FSIZE, &oldLimit);
    for (const auto& builtin: exports().getFormats().getFormats()) {
        SCOPED_TRACE(builtin->getId());
        auto parameters = xoj::test::exportParameters(control.get(), builtin->getId());
        parameters->qualityParameter = {EXPORT_QUALITY_DPI, 20};
        const fs::path target = dir / (std::string("full.") + builtin->getFileType().extension);
        const OutputSource source = control->handToOutput();
        for (const auto& file: builtin->getOutputFiles(source, target, *parameters)) {
            std::ofstream(file) << "old";
        }
        const auto before = files();

        rlimit tiny = oldLimit;
        tiny.rlim_cur = 8;
        setrlimit(RLIMIT_FSIZE, &tiny);
        CancelAfter listener(0);
        const std::string error = builtin->run(control.get(), source, target, *parameters, listener);
        setrlimit(RLIMIT_FSIZE, &oldLimit);

        EXPECT_EQ(error, "") << "a cancelled export showed an error although old files were kept";
        EXPECT_EQ(files(), before);
        for (const auto& name: before) {
            EXPECT_EQ(content(dir / name), "old") << name;
            fs::remove(dir / name);
        }
    }
    std::signal(SIGXFSZ, previousHandler);
}
#endif

TEST_F(ExportRunnerGtk, anExportCancelledBeforeItBeginsWritesNothing) {
    std::ofstream(dir / "out.pdf") << "old";
    HeldWorker worker;  // Else it may have written the page before cancel(), and a message rightly says so
    worker.hold(*control->getScheduler(), JOB_PRIORITY_NONE);
    xoj::test::startPdfExport(control.get(), dir / "out.pdf");
    exports().cancel();
    worker.release();
    ASSERT_TRUE(waitFor([&] { return !exports().isRunning(); }));
    pump();
    EXPECT_EQ(openDialog(), nullptr);
    EXPECT_EQ(files(), (std::set<std::string>{"out.pdf"}));
    EXPECT_EQ(content(dir / "out.pdf"), "old");
}

TEST_F(ExportRunnerGtk, aFormatWhichAsksForItSuggestsANameOfNoFile) {
    addFormat();
    const auto pdfParams = xoj::test::exportParameters(control.get(), "pdf");
    std::ofstream(dir / "lab.pdf") << "x";
    EXPECT_EQ(exports().suggestTarget(*pdfParams, dir / "lab"), dir / "lab") << "as today";

    const auto params = xoj::test::exportParameters(control.get(), "test/scripted");
    EXPECT_EQ(exports().suggestTarget(*params, dir / "lab"), dir / "lab.txt");
    std::ofstream(dir / "lab.txt") << "x";
    EXPECT_EQ(exports().suggestTarget(*params, dir / "lab"), dir / "lab-2.txt");
    std::ofstream(dir / "lab-2.txt") << "x";
    EXPECT_EQ(exports().suggestTarget(*params, dir / "lab"), dir / "lab-3.txt");

    // A cancelled export does NOT mark the target as written by this session (Fault 5)
    startScripted("lab.txt");
    exports().cancel();
    pump();
    format->task.reset();
    EXPECT_EQ(exports().suggestTarget(*params, dir / "lab"), dir / "lab-3.txt")
            << "a cancelled export counted as written";

    // One which an export really wrote may be written again
    startScripted("lab.txt");
    format->task->finish(ExportOutcome::Done);
    format->task.reset();
    EXPECT_EQ(exports().suggestTarget(*params, dir / "lab"), dir / "lab.txt");

    // A multi-file format checks getOutputFiles() (K5)
    format->perPage = true;
    std::ofstream(dir / "pages-1.txt") << "foreign";
    EXPECT_EQ(exports().suggestTarget(*params, dir / "pages"), dir / "pages-2.txt");
    startScripted("pages.txt");
    std::ofstream(dir / "pages-2.txt") << "new";
    format->task->finish(ExportOutcome::Done);
    format->task.reset();
    EXPECT_EQ(exports().suggestTarget(*params, dir / "pages"), dir / "pages.txt");
}

TEST_F(ExportRunnerGtk, exportDialogPassesSuggestedNameToTheFileChooser) {
    addFormat();
    control->getDocument()->setFilepath(dir / "lab.xopp");
    std::ofstream(dir / "lab_annotated.txt") << "existing";

    control->exportAs();
    pump();
    GtkWindow* dialog = findToplevel([](GtkWidget* w) {
        return ADW_IS_WINDOW(w) && g_strcmp0(gtk_window_get_title(GTK_WINDOW(w)), "Export") == 0;
    });
    ASSERT_NE(dialog, nullptr);
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);
    adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(dialog, "cbtExportFormat")), row);
    g_signal_emit_by_name(byBuildId(dialog, "btOk"), "clicked");

    GtkWindow* chooser = nullptr;
    ASSERT_TRUE(waitFor([&] {
        chooser = findToplevel([](GtkWidget* w) { return GTK_IS_FILE_CHOOSER(w); });
        return chooser != nullptr;
    }));
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    char* name = gtk_file_chooser_get_current_name(GTK_FILE_CHOOSER(chooser));
    ASSERT_NE(name, nullptr);
    EXPECT_STREQ(name, "lab_annotated-2.txt") << "the export dialog did not pass the suggested unused name";
    g_free(name);
    gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_CANCEL);
    G_GNUC_END_IGNORE_DEPRECATIONS
    pump();
}

TEST_F(ExportRunnerGtk, theDialogShowsTheFieldsOfAFormatAndRemembersThemInSettingsFile) {
    addFormat();
    const auto open = [&](std::unique_ptr<ExportParameters>& result, Settings* settings) {
        return std::make_unique<xoj::popup::ExportDialog>(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); }, control->getDocument(), settings);
    };
    const auto switchRow = [&](GtkWindow* win) {
        return findWidget(GTK_WIDGET(win), [](GtkWidget* w) {
            return ADW_IS_SWITCH_ROW(w) &&
                   std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "A line";
        });
    };
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);
    control->getSettings()->save();  // Start clean so flush() below only writes if ExportDialog marks settings dirty

    std::unique_ptr<ExportParameters> result;
    {
        auto dialog = open(result, control->getSettings());
        GtkWindow* win = dialog->getWindow();
        GtkWidget* formats = byBuildId(win, "cbtExportFormat");
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), row);
        EXPECT_STREQ(adw_action_row_get_subtitle(ADW_ACTION_ROW(formats)), "Words <only>");
        EXPECT_FALSE(gtk_widget_get_visible(byBuildId(win, "cbBackgroundType")));
        GtkWidget* sw = switchRow(win);
        ASSERT_NE(sw, nullptr);

        // When no built-in options are visible, the format's fields stand under "Options" (Fault 14)
        auto* group = ADW_PREFERENCES_GROUP(gtk_widget_get_ancestor(sw, ADW_TYPE_PREFERENCES_GROUP));
        ASSERT_NE(group, nullptr);
        EXPECT_STREQ(adw_preferences_group_get_title(group), "Options");

        adw_switch_row_set_active(ADW_SWITCH_ROW(sw), true);
        // Back and forth keeps it, and a built-in format has no such row
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), 0);
        EXPECT_EQ(switchRow(win), nullptr);
        EXPECT_TRUE(gtk_widget_get_visible(byBuildId(win, "cbBackgroundType")));
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), row);
        ASSERT_NE(switchRow(win), nullptr);
        EXPECT_TRUE(adw_switch_row_get_active(ADW_SWITCH_ROW(switchRow(win))));
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(byBuildId(win, "btOk"), "clicked");
        pump();
    }
    ASSERT_TRUE(result);
    EXPECT_EQ(result->format, format);
    const auto* value = xoj::json::find(result->options, "line");
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(std::get<bool>(value->data), true);

    // Must be persisted to settings.xml by ExportDialog marking settings dirty (Fault 11)
    control->getSettings()->flush();
    Settings reloaded(Util::getConfigFile("settings.xml"));
    reloaded.load();

    std::unique_ptr<ExportParameters> again;
    auto dialog = open(again, &reloaded);
    adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(dialog->getWindow(), "cbtExportFormat")), row);
    ASSERT_NE(switchRow(dialog->getWindow()), nullptr);
    EXPECT_TRUE(adw_switch_row_get_active(ADW_SWITCH_ROW(switchRow(dialog->getWindow()))))
            << "options were not saved to settings.xml";
    gtk_window_destroy(dialog->getWindow());
    pump();
}

TEST_F(ExportRunnerGtk, enterInAFieldOfAFormatExports) {
    format->customOptions = {field("text", "prefix", "Prefix")};
    addFormat();
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);
    control->getSettings()->save();  // Start clean so flush() below only writes if ExportDialog marks settings dirty

    std::unique_ptr<ExportParameters> result;
    xoj::popup::PopupWindowWrapper<xoj::popup::ExportDialog> popup(
            control->getGladeSearchPath(), exports().getFormats(), size_t(1), size_t(3), false,
            [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); }, control->getDocument(),
            control->getSettings());
    GtkWindow* win = popup.getPopup()->getWindow();
    adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(win, "cbtExportFormat")), row);
    popup.show(control->getGtkWindow());
    xoj::test::runMainLoop(50);

    GtkWidget* entry = findWidget(GTK_WIDGET(win), [](GtkWidget* w) {
        return ADW_IS_ENTRY_ROW(w) && std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "Prefix";
    });
    ASSERT_NE(entry, nullptr);
    gtk_editable_set_text(GTK_EDITABLE(entry), "notes");
    GtkWidget* text = findWidget(entry, [](GtkWidget* w) { return GTK_IS_TEXT(w); });
    ASSERT_NE(text, nullptr);
    g_signal_emit_by_name(text, "activate");
    xoj::test::runMainLoop(150);

    ASSERT_TRUE(result) << "Enter in a format field did not export";
    const auto* value = xoj::json::find(result->options, "prefix");
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(std::get<std::string>(value->data), "notes");
}

TEST_F(ExportRunnerGtk, theFormatListShowsACheckMarkOnTheChosenFormat) {
    addFormat();
    xoj::popup::ExportDialog dialog(
            control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
            [](std::unique_ptr<ExportParameters>) {}, control->getDocument(), control->getSettings());
    GtkWindow* win = dialog.getWindow();
    gtk_window_present(win);
    xoj::test::runMainLoop(100);

    GtkWidget* row = byBuildId(win, "cbtExportFormat");
    ASSERT_NE(row, nullptr);
    gtk_widget_activate(row);
    xoj::test::runMainLoop(150);

    GtkWidget* pop = findWidget(row, [](GtkWidget* w) { return GTK_IS_POPOVER(w); });
    ASSERT_NE(pop, nullptr);
    ASSERT_TRUE(gtk_widget_get_visible(pop));

    auto countVisibleChecks = [&](int& total, int& opaque) {
        total = 0;
        opaque = 0;
        findWidget(pop, [&](GtkWidget* w) {
            if (GTK_IS_IMAGE(w)) {
                const char* icon = gtk_image_get_icon_name(GTK_IMAGE(w));
                if (icon && std::string(icon).find("object-select") != std::string::npos) {
                    ++total;
                    if (gtk_widget_get_opacity(w) > 0.5) {
                        ++opaque;
                    }
                }
            }
            return false;
        });
    };

    int total = 0;
    int opaque = 0;
    countVisibleChecks(total, opaque);
    EXPECT_EQ(total, static_cast<int>(exports().getFormats().getFormats().size()));
    EXPECT_EQ(opaque, 1);

    adw_combo_row_set_selected(ADW_COMBO_ROW(row), 2);
    pump();
    countVisibleChecks(total, opaque);
    EXPECT_EQ(opaque, 1);

    gtk_popover_popdown(GTK_POPOVER(pop));
    gtk_window_destroy(win);
    pump();
}

TEST_F(ExportRunnerGtk, theDialogKeepsItsOwnListWhenAFormatGoesAway) {
    addFormat();
    auto second = std::make_shared<ScriptedFormat>("test/second", "Second");
    auto secondReg = exports().getFormats().add(second);
    const auto firstRow = static_cast<guint>(exports().getFormats().getFormats().size() - 2);
    const auto secondRow = firstRow + 1;

    // Removing the first format while the dialog is open must not shift the row of the second format
    std::unique_ptr<ExportParameters> pickedSecond;
    {
        xoj::popup::ExportDialog dialog(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { pickedSecond = std::move(p); }, control->getDocument(),
                control->getSettings());
        registration.reset();
        GtkWindow* win = dialog.getWindow();
        adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(win, "cbtExportFormat")), secondRow);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(byBuildId(win, "btOk"), "clicked");
        pump();
    }
    ASSERT_TRUE(pickedSecond);
    EXPECT_EQ(pickedSecond->format, second);

    // Selecting a format that was removed while the dialog was open still identifies it, and askAndStart refuses it
    // without asking an overwrite question
    std::unique_ptr<ExportParameters> pickedGone;
    {
        xoj::popup::ExportDialog dialog(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { pickedGone = std::move(p); }, control->getDocument(),
                control->getSettings());
        secondReg.reset();
        GtkWindow* win = dialog.getWindow();
        adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(win, "cbtExportFormat")), firstRow);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(byBuildId(win, "btOk"), "clicked");
        pump();
    }
    ASSERT_TRUE(pickedGone);
    EXPECT_EQ(pickedGone->format, second);

    const fs::path sourceFile = dir / "origin.txt";
    std::ofstream(sourceFile) << "keep";
    control->getDocument()->setMadeFrom(sourceFile);
    exports().askAndStart(sourceFile, std::move(pickedGone));
    EXPECT_NE(takeDialog().find("Second is not there any more."), std::string::npos);
    EXPECT_EQ(content(sourceFile), "keep");
}

TEST_F(ExportRunnerGtk, aFormatWhichGoesDuringTheReplaceQuestionIsRefused) {
    addFormat();
    const fs::path made = dir / "origin.txt";
    std::ofstream(made) << "keep";
    control->getDocument()->setMadeFrom(made);
    exports().askAndStart(made, xoj::test::exportParameters(control.get(), "test/scripted"));
    AdwMessageDialog* question = openDialog();
    ASSERT_NE(question, nullptr);
    registration.reset();
    adw_message_dialog_response(question, std::to_string(GTK_RESPONSE_OK).c_str());
    xoj::test::runMainLoop(150);
    EXPECT_FALSE(format->task);
    EXPECT_NE(takeDialog().find("Scripted is not there any more."), std::string::npos);
    EXPECT_EQ(content(made), "keep");
}

TEST_F(ExportRunnerGtk, theDialogRefusesInvalidFormatOptions) {
    xoj::form::FormField checked = field("text", "prefix", "Prefix");
    checked.check = [](const xoj::json::Value& value, const xoj::json::Object&) -> std::string {
        const auto* text = std::get_if<std::string>(&value.data);
        return (!text || text->empty()) ? "Give a prefix." : "";
    };
    format->customOptions = {std::move(checked)};
    addFormat();
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);
    control->getSettings()->save();  // Start clean so flush() below only writes if ExportDialog marks settings dirty

    std::unique_ptr<ExportParameters> result;
    {
        xoj::popup::ExportDialog dialog(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); }, control->getDocument(),
                control->getSettings());
        GtkWindow* win = dialog.getWindow();
        adw_combo_row_set_selected(ADW_COMBO_ROW(byBuildId(win, "cbtExportFormat")), row);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(byBuildId(win, "btOk"), "clicked");
        pump();
        EXPECT_EQ(result, nullptr) << "accepted an empty required option";

        GtkWidget* entry = findWidget(GTK_WIDGET(win), [](GtkWidget* w) {
            return ADW_IS_ENTRY_ROW(w) &&
                   std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "Prefix";
        });
        ASSERT_NE(entry, nullptr);
        gtk_editable_set_text(GTK_EDITABLE(entry), "ch1");
        g_signal_emit_by_name(byBuildId(win, "btOk"), "clicked");
        pump();
    }
    ASSERT_TRUE(result);
    const auto* value = xoj::json::find(result->options, "prefix");
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(std::get<std::string>(value->data), "ch1");
}

TEST_F(ExportRunnerGtk, staleProgressDoesNotOverwriteANewExport) {
    addFormat();
    startScripted("first.txt");
    format->task->setMaximumState(4);
    format->task->setCurrentState(5);  // Beyond maximum: clamped, and queued for the main loop
    format->task->finish(ExportOutcome::Done);
    format->task.reset();

    startScripted("second.txt");
    pump();
    EXPECT_STREQ(barText(), "Exporting \"second.txt\"");
    EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(byId("pgState"))), 0.0, 1e-9);

    format->task->setMaximumState(2);
    format->task->setCurrentState(5);  // Clamped to 1.0
    pump();
    EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(byId("pgState"))), 1.0, 1e-9);
}

// S1 probe 1: Control is destroyed while a main-loop export is running, then the format calls finish()
TEST_F(ExportRunnerGtk, controlGoingThenTheFormatFinishesDoesNotCrash) {
    format->finishOnCancel = false;
    addFormat();
    startScripted();
    auto task = format->task;
    format->task.reset();
    ToolFixture::tearDown();
    EXPECT_EQ(format->cancels, 1);
    task->finish(ExportOutcome::Done);
    xoj::test::runMainLoop(50);
}

// S1 probe 2: Format Registration is destroyed inside ~Control (as a plugin's is, after DocumentCloser)
TEST_F(ExportRunnerGtk, registrationDestroyedInsideControlDestructorDoesNotCrash) {
    auto shared = std::make_shared<xoj::util::Registration>(exports().getFormats().add(format));
    CommandSpec spec;
    spec.id = "test.export-holder";
    spec.label = "Holder";
    spec.run = [shared]() {};
    auto command = control->getCommands().add(std::move(spec));
    ASSERT_TRUE(command);
    startScripted();
    shared.reset();
    ToolFixture::tearDown();
    EXPECT_EQ(format->cancels, 1);
    format->task.reset();
    xoj::test::runMainLoop(50);
}

// Built-in export running when Control is torn down: stops cleanly, leaves no stray files, and afterRun is safe
TEST_F(ExportRunnerGtk, controlGoingDuringABuiltInExportStopsCleanly) {
    std::ofstream(dir / "out.pdf") << "old";
    xoj::test::startPdfExport(control.get(), dir / "out.pdf");
    ToolFixture::tearDown();
    xoj::test::runMainLoop(50);
    EXPECT_EQ(files(), (std::set<std::string>{"out.pdf"}));
}

}  // namespace
