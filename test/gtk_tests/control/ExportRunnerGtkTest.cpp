/*
 * Xournal++
 *
 * The export registry of the window and the export which runs: formats which come and go, Cancel, the question when the
 * window is to close, the suggested name and the fields of a format in the export dialog
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <adwaita.h>
#include <glib.h>
#include <gtk/gtk.h>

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

#include "ExportStart.h"
#include "ToolFixture.h"
#include "WaitFor.h"

namespace {
using xoj::exporting::ExportFormat;
using xoj::exporting::ExportTask;

bool waitFor(const std::function<bool()>& condition) { return xoj::test::waitFor(condition, 20); }

AdwMessageDialog* openDialog() {
    GListModel* windows = gtk_window_get_toplevels();
    for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
        auto* w = static_cast<GtkWidget*>(g_list_model_get_item(windows, i));
        g_object_unref(w);
        if (ADW_IS_MESSAGE_DIALOG(w) && gtk_widget_get_visible(w)) {
            return ADW_MESSAGE_DIALOG(w);
        }
    }
    return nullptr;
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
        return {.pageRanges = true, .background = false};
    }
    std::string getDescription() const override { return "Words <only>"; }
    std::vector<xoj::form::FormField> getOptions() const override {
        if (!customOptions.empty()) {
            return customOptions;
        }
        return {field("switch", "line", "A line")};
    }
    bool suggestsUnusedName() const override { return true; }
    std::string run(Control*, const OutputSource&, const fs::path&, const ExportParameters&,
                    ProgressListener&) const override {
        return "not used";
    }
    void start(Control&, const std::shared_ptr<ExportTask>& started) const override {
        task = started;
        started->setCancelHandler([this]() {
            ++cancels;
            task->finish({});
        });
    }

    std::string id;
    std::string name;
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
    bool isCancelled() const override { return told >= steps; }

    size_t steps;
    size_t told = 0;
    size_t maximum = 0;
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
        if (format->task) {
            format->task->finish({});
            format->task.reset();
        }
        waitFor([&] { return !control->getExports().isRunning(); });
        while (takeDialog() != "") {}
        registration.reset();
        ToolFixture::tearDown();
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

TEST_F(ExportRunnerGtk, theBarNamesTheExportCountsItsPagesAndCancelsIt) {
    addFormat();
    EXPECT_FALSE(gtk_widget_get_visible(byId("btCancelExport")));
    startScripted();
    ASSERT_TRUE(format->task);
    EXPECT_TRUE(exports().isRunning());
    EXPECT_TRUE(control->isBlocked());
    EXPECT_TRUE(gtk_widget_get_visible(byId("btCancelExport")));
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\"");
    format->task->setMaximumState(3);
    format->task->setCurrentState(2);
    pump();
    EXPECT_STREQ(barText(), "Exporting \"notes.txt\": page 2 of 3");
    EXPECT_NEAR(gtk_progress_bar_get_fraction(GTK_PROGRESS_BAR(byId("pgState"))), 2.0 / 3.0, 1e-9);

    g_signal_emit_by_name(byId("btCancelExport"), "clicked");
    EXPECT_EQ(format->cancels, 1);
    pump();
    EXPECT_FALSE(exports().isRunning());
    EXPECT_FALSE(control->isBlocked());
    EXPECT_FALSE(gtk_widget_get_visible(byId("btCancelExport")));
    EXPECT_EQ(openDialog(), nullptr) << "a cancelled export has nothing to tell";
    format->task.reset();

    // The next one has a button which works again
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
        format->task->finish({});
    });
    registration.reset();
    EXPECT_TRUE(thereWhenCancelled);
    EXPECT_FALSE(exports().isRunning());

    format->task.reset();
    xoj::test::startExport(control.get(), dir / "late.txt", std::move(later));
    EXPECT_NE(takeDialog().find("Scripted is not there any more."), std::string::npos);
    EXPECT_FALSE(format->task);
}

TEST_F(ExportRunnerGtk, closingCanCancelTheExportAndCloseAtOnce) {
    addFormat();
    startScripted();
    bool closed = false;
    control->getDocumentCloser().close([&](bool) { closed = true; }, false, true, true);
    control->getDocumentCloser().close([](bool) {}, false, true, true);  // One question, however often
    ASSERT_NE(openDialog(), nullptr);
    AdwMessageDialog* question = openDialog();
    EXPECT_EQ(headingOf(question), "\"notes.txt\" is still being written");
    adw_message_dialog_response(question, "2");  // Cancel Export
    EXPECT_TRUE(waitFor([&] { return closed; }));
    EXPECT_EQ(format->cancels, 1);
    EXPECT_EQ(openDialog(), nullptr);
}

TEST_F(ExportRunnerGtk, whatAFailedExportSaysIsShown) {
    addFormat();
    startScripted();
    bool closed = true;
    control->getDocumentCloser().close([&](bool ok) { closed = ok; }, false, true, true);
    format->task->finish("The words could not be found.");
    EXPECT_FALSE(closed) << "the window stays for the message";
    EXPECT_NE(takeDialog().find("The words could not be found."), std::string::npos);
    pump();
    EXPECT_EQ(openDialog(), nullptr) << "the question about closing stayed behind";
}

// Every built-in format stops where it can: nothing is replaced, and no file is left
TEST_F(ExportRunnerGtk, aCancelledExportOfABuiltInFormatLeavesTheOldFilesAsTheyWere) {
    for (const auto& builtin: exports().getFormats().getFormats()) {
        for (const PdfExportBackend backend:
             {PdfExportBackend(PdfExportBackend::DEFAULT), PdfExportBackend(PdfExportBackend::CAIRO)}) {
            if (backend == PdfExportBackend(PdfExportBackend::CAIRO) && !builtin->getCapabilities().pdfBackend) {
                continue;
            }
            const bool pages = builtin->getCapabilities().pageRanges;
            // At once, and after the first page
            for (const size_t steps: pages ? std::vector<size_t>{0, 1} : std::vector<size_t>{0}) {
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
                if (steps == 1) {
                    EXPECT_EQ(listener.told, 1U) << "it went on after it was cancelled";
                }
                for (const auto& name: before) {
                    fs::remove(dir / name);
                }
            }
        }
    }
}

TEST_F(ExportRunnerGtk, anExportCancelledBeforeItBeginsWritesNothing) {
    std::ofstream(dir / "out.pdf") << "old";
    xoj::test::startPdfExport(control.get(), dir / "out.pdf");
    exports().cancel();  // The job has not told the main loop yet, whatever it did
    ASSERT_TRUE(waitFor([&] { return !exports().isRunning(); }));
    pump();
    EXPECT_EQ(openDialog(), nullptr);
    EXPECT_EQ(files(), (std::set<std::string>{"out.pdf"}));
}

TEST_F(ExportRunnerGtk, aFormatWhichAsksForItSuggestsANameOfNoFile) {
    addFormat();
    const auto pdf = exports().getFormats().find("pdf");
    std::ofstream(dir / "lab.pdf") << "x";
    EXPECT_EQ(exports().suggestTarget(*pdf, dir / "lab"), dir / "lab") << "as today";

    EXPECT_EQ(exports().suggestTarget(*format, dir / "lab"), dir / "lab.txt");
    std::ofstream(dir / "lab.txt") << "x";
    EXPECT_EQ(exports().suggestTarget(*format, dir / "lab"), dir / "lab-2.txt");
    std::ofstream(dir / "lab-2.txt") << "x";
    EXPECT_EQ(exports().suggestTarget(*format, dir / "lab"), dir / "lab-3.txt");

    // One which an export wrote may be written again
    startScripted("lab.txt");
    format->task->finish({});
    EXPECT_EQ(exports().suggestTarget(*format, dir / "lab"), dir / "lab.txt");
}

TEST_F(ExportRunnerGtk, theDialogShowsTheFieldsOfAFormatAndRemembersThem) {
    addFormat();
    const auto open = [&](std::unique_ptr<ExportParameters>& result) {
        return std::make_unique<xoj::popup::ExportDialog>(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); }, control->getDocument(),
                control->getSettings());
    };
    const auto find = [](GtkWidget* root, const auto& self, const std::function<bool(GtkWidget*)>& is) -> GtkWidget* {
        if (is(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = self(c, self, is)) {
                return found;
            }
        }
        return nullptr;
    };
    const auto switchRow = [&](GtkWindow* win) {
        return find(GTK_WIDGET(win), find, [](GtkWidget* w) {
            return ADW_IS_SWITCH_ROW(w) &&
                   std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "A line";
        });
    };
    const auto named = [&](GtkWindow* win, const char* name) {
        return find(GTK_WIDGET(win), find, [name](GtkWidget* w) {
            const char* id = GTK_IS_BUILDABLE(w) ? gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)) : nullptr;
            return id && std::string(id) == name;
        });
    };
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);

    std::unique_ptr<ExportParameters> result;
    {
        auto dialog = open(result);
        GtkWindow* win = dialog->getWindow();
        GtkWidget* formats = named(win, "cbtExportFormat");
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), row);
        EXPECT_STREQ(adw_action_row_get_subtitle(ADW_ACTION_ROW(formats)), "Words <only>");
        EXPECT_FALSE(gtk_widget_get_visible(named(win, "cbBackgroundType")));
        ASSERT_NE(switchRow(win), nullptr);
        adw_switch_row_set_active(ADW_SWITCH_ROW(switchRow(win)), true);
        // Back and forth keeps it, and a built-in format has no such row
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), 0);
        EXPECT_EQ(switchRow(win), nullptr);
        EXPECT_TRUE(gtk_widget_get_visible(named(win, "cbBackgroundType")));
        adw_combo_row_set_selected(ADW_COMBO_ROW(formats), row);
        ASSERT_NE(switchRow(win), nullptr);
        EXPECT_TRUE(adw_switch_row_get_active(ADW_SWITCH_ROW(switchRow(win))));
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(named(win, "btOk"), "clicked");
        pump();
    }
    ASSERT_TRUE(result);
    EXPECT_EQ(result->format, format);
    const auto* value = xoj::json::find(result->options, "line");
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(std::get<bool>(value->data), true);

    std::unique_ptr<ExportParameters> again;
    auto dialog = open(again);
    adw_combo_row_set_selected(ADW_COMBO_ROW(named(dialog->getWindow(), "cbtExportFormat")), row);
    ASSERT_NE(switchRow(dialog->getWindow()), nullptr);
    EXPECT_TRUE(adw_switch_row_get_active(ADW_SWITCH_ROW(switchRow(dialog->getWindow())))) << "not remembered";
    gtk_window_destroy(dialog->getWindow());
    pump();
}

TEST_F(ExportRunnerGtk, theDialogKeepsItsOwnListWhenAFormatGoesAway) {
    addFormat();
    auto second = std::make_shared<ScriptedFormat>("test/second", "Second");
    auto secondReg = exports().getFormats().add(second);
    const auto firstRow = static_cast<guint>(exports().getFormats().getFormats().size() - 2);
    const auto secondRow = firstRow + 1;

    const auto find = [](GtkWidget* root, const auto& self, const char* name) -> GtkWidget* {
        if (GTK_IS_BUILDABLE(root) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(root)), name) == 0) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = self(c, self, name)) {
                return found;
            }
        }
        return nullptr;
    };

    // Removing the first format while the dialog is open must not shift the row of the second format
    std::unique_ptr<ExportParameters> pickedSecond;
    {
        xoj::popup::ExportDialog dialog(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { pickedSecond = std::move(p); }, control->getDocument(),
                control->getSettings());
        registration.reset();
        GtkWindow* win = dialog.getWindow();
        adw_combo_row_set_selected(ADW_COMBO_ROW(find(GTK_WIDGET(win), find, "cbtExportFormat")), secondRow);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(find(GTK_WIDGET(win), find, "btOk"), "clicked");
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
        adw_combo_row_set_selected(ADW_COMBO_ROW(find(GTK_WIDGET(win), find, "cbtExportFormat")), firstRow);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(find(GTK_WIDGET(win), find, "btOk"), "clicked");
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

TEST_F(ExportRunnerGtk, theDialogRefusesInvalidFormatOptions) {
    xoj::form::FormField checked = field("text", "prefix", "Prefix");
    checked.check = [](const xoj::json::Value& value, const xoj::json::Object&) -> std::string {
        const auto* text = std::get_if<std::string>(&value.data);
        return (!text || text->empty()) ? "Give a prefix." : "";
    };
    format->customOptions = {std::move(checked)};
    addFormat();
    const auto row = static_cast<guint>(exports().getFormats().getFormats().size() - 1);

    const auto find = [](GtkWidget* root, const auto& self, const std::function<bool(GtkWidget*)>& is) -> GtkWidget* {
        if (is(root)) {
            return root;
        }
        for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
            if (GtkWidget* found = self(c, self, is)) {
                return found;
            }
        }
        return nullptr;
    };
    const auto named = [&](GtkWindow* win, const char* name) {
        return find(GTK_WIDGET(win), find, [name](GtkWidget* w) {
            return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), name) == 0;
        });
    };

    std::unique_ptr<ExportParameters> result;
    {
        xoj::popup::ExportDialog dialog(
                control->getGladeSearchPath(), exports().getFormats(), 1, 3, false,
                [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); }, control->getDocument(),
                control->getSettings());
        GtkWindow* win = dialog.getWindow();
        adw_combo_row_set_selected(ADW_COMBO_ROW(named(win, "cbtExportFormat")), row);
        gtk_window_present(win);
        pump();
        g_signal_emit_by_name(named(win, "btOk"), "clicked");
        pump();
        EXPECT_EQ(result, nullptr) << "accepted an empty required option";

        GtkWidget* entry = find(GTK_WIDGET(win), find, [](GtkWidget* w) {
            return ADW_IS_ENTRY_ROW(w) &&
                   std::string(adw_preferences_row_get_title(ADW_PREFERENCES_ROW(w))) == "Prefix";
        });
        ASSERT_NE(entry, nullptr);
        gtk_editable_set_text(GTK_EDITABLE(entry), "ch1");
        g_signal_emit_by_name(named(win, "btOk"), "clicked");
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
    format->task->finish({});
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

}  // namespace
