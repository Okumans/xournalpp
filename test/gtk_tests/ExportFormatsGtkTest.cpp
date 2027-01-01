/*
 * Xournal++
 *
 * Characterization of export as the user reaches it: the export dialog, the file chooser and the export job.
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <adwaita.h>
#include <cairo-pdf.h>
#include <config-test.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <zlib.h>

#include "control/Control.h"
#include "control/ExportStart.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/XournalScheduler.h"
#include "control/settings/Settings.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/GladeSearchpath.h"
#include "gui/MainWindow.h"
#include "gui/dialog/ExportDialog.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"

#include "WaitFor.h"
#include "filesystem.h"

namespace {
using xoj::test::runMainLoop;
using xoj::test::waitFor;

template <class Predicate>
GtkWidget* findWidget(GtkWidget* root, const Predicate& matches) {
    if (matches(root)) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findWidget(c, matches)) {
            return found;
        }
    }
    return nullptr;
}

GtkWidget* byId(GtkWindow* window, const char* id) {
    GtkWidget* widget = findWidget(GTK_WIDGET(window), [id](GtkWidget* w) {
        return GTK_IS_BUILDABLE(w) && g_strcmp0(gtk_buildable_get_buildable_id(GTK_BUILDABLE(w)), id) == 0;
    });
    EXPECT_NE(widget, nullptr) << id;
    return widget;
}

template <class Predicate>
GtkWindow* findToplevel(const Predicate& matches) {
    GtkWindow* found = nullptr;
    GList* list = gtk_window_list_toplevels();
    for (GList* l = list; l && !found; l = l->next) {
        if (matches(GTK_WIDGET(l->data)) && gtk_widget_get_visible(GTK_WIDGET(l->data))) {
            found = GTK_WINDOW(l->data);
        }
    }
    g_list_free(list);
    return found;
}

/// The text of the message dialog that is open, or "" if there is none. Closes it.
std::string takeMessage() {
    GtkWindow* dialog = findToplevel([](GtkWidget* w) { return ADW_IS_MESSAGE_DIALOG(w); });
    if (!dialog) {
        return "";
    }
    auto* message = ADW_MESSAGE_DIALOG(dialog);
    const char* heading = adw_message_dialog_get_heading(message);
    std::string text = heading ? heading : "";
    if (const char* body = adw_message_dialog_get_body(message); body && *body) {
        text += std::string(text.empty() ? "" : "\n") + body;
    }
    gtk_window_destroy(dialog);
    runMainLoop(20);
    return text;
}

std::string readGz(const fs::path& path) {
    std::string content;
    if (gzFile f = gzopen(path.string().c_str(), "rb")) {
        char buf[4096];
        for (int n; (n = gzread(f, buf, sizeof(buf))) > 0;) {
            content.append(buf, static_cast<size_t>(n));
        }
        gzclose(f);
    }
    return content;
}

std::string head(const fs::path& path, size_t length) {
    std::ifstream in(path, std::ios::binary);
    std::string content(length, '\0');
    in.read(content.data(), static_cast<std::streamsize>(length));
    content.resize(static_cast<size_t>(in.gcount()));
    return content;
}

std::vector<std::string> formatNames(GtkWindow* dialog) {
    std::vector<std::string> names;
    GListModel* model = adw_combo_row_get_model(ADW_COMBO_ROW(byId(dialog, "cbtExportFormat")));
    for (guint i = 0; model && i < g_list_model_get_n_items(model); ++i) {
        auto* item = GTK_STRING_OBJECT(g_list_model_get_item(model, i));
        names.emplace_back(gtk_string_object_get_string(item));
        g_object_unref(item);
    }
    return names;
}

// The rows of the format list
enum Row : guint { PDF, PNG, SVG, XOJ, LEGACY };

class ExportFormatsGtkTest: public ::testing::Test {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        adw_init();
        dir = fs::temp_directory_path() / "xopp_gtk_export_formats";
        fs::remove_all(dir);
        fs::create_directories(dir);
        paths.addSearchDirectory(fs::path(PROJECT_BINARY_DIR) / "ui");
        paths.addSearchDirectory(fs::path(PROJECT_SOURCE_DIR) / "ui");

        static int appCounter = 0;
        const std::string appId = "com.github.xournalpp.ExportFormatsGtkTest.t" + std::to_string(++appCounter);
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
        Document* doc = control->getDocument();
        {
            const DocumentWrite write(*doc);
            while (doc->getPageCount() > 0) {
                doc->deletePage(write, 0);
            }
            while (doc->getPageCount() < 3) {
                doc->addPage(write, std::make_shared<XojPage>(200, 260));
            }
        }
    }

    void TearDown() override {
        if (control) {
            control->getScheduler()->stop();
            runMainLoop(30);
            closeOtherWindows();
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

    /// Closes what a test left open, so that it does not show up in the tests that follow. GTK's file chooser opens a
    /// message of its own when it is cancelled while it still lists the folder.
    void closeOtherWindows() {
        std::vector<GtkWindow*> others;
        GList* list = gtk_window_list_toplevels();
        for (GList* l = list; l; l = l->next) {
            if (l->data != control->getGtkWindow() && gtk_widget_get_mapped(GTK_WIDGET(l->data))) {
                others.push_back(GTK_WINDOW(l->data));
            }
        }
        g_list_free(list);
        for (GtkWindow* other: others) {
            gtk_window_destroy(other);
        }
        runMainLoop(30);
    }

    /// What the dialog hands over for a row of the format list; `setup` changes the settings first
    template <class Setup>
    std::unique_ptr<ExportParameters> parametersFor(Row row, Setup setup, bool hasPdfBackground = false) {
        std::unique_ptr<ExportParameters> result;
        xoj::popup::ExportDialog dialog(&paths, control->getExports().getFormats(), 2, 3, hasPdfBackground,
                                        [&](std::unique_ptr<ExportParameters> p) { result = std::move(p); });
        adw_combo_row_set_selected(ADW_COMBO_ROW(byId(dialog.getWindow(), "cbtExportFormat")), row);
        setup(dialog.getWindow());
        gtk_window_present(dialog.getWindow());
        runMainLoop(20);
        g_signal_emit_by_name(byId(dialog.getWindow(), "btOk"), "clicked");
        runMainLoop(20);
        return result;
    }
    std::unique_ptr<ExportParameters> parametersFor(Row row) {
        return parametersFor(row, [](GtkWindow*) {});
    }

    /// Runs the export and returns the message shown to the user
    std::string exportTo(const fs::path& path, std::unique_ptr<ExportParameters> parameters) {
        xoj::test::startExport(control.get(), path, std::move(parameters));
        EXPECT_TRUE(waitFor([&] { return !control->getExports().isRunning(); }));
        runMainLoop(50);
        return takeMessage();
    }

    /// As "Export as PDF" does
    std::string exportPdf(const fs::path& path) {
        return exportTo(path, xoj::test::exportParameters(control.get(), "pdf"));
    }

    /// Makes `path` a two page PDF and makes it the background of the document
    void useBackgroundPdf(const fs::path& path, bool attach) {
        cairo_surface_t* s = cairo_pdf_surface_create(path.string().c_str(), 200, 260);
        cairo_t* cr = cairo_create(s);
        cairo_show_page(cr);
        cairo_show_page(cr);
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        ASSERT_TRUE(control->getDocument()->readPdf(path, true, attach));
    }

    std::vector<std::string> files() const {
        std::vector<std::string> names;
        for (const auto& e: fs::directory_iterator(dir)) {
            names.push_back(e.path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    fs::path dir;
    GladeSearchpath paths;
    GtkApplication* app = nullptr;
    std::unique_ptr<Control> control;
    std::unique_ptr<MainWindow> window;
};

using Names = std::vector<std::string>;

TEST_F(ExportFormatsGtkTest, DialogOffersTheFiveFormatsAndStartsWithPdf) {
    xoj::popup::ExportDialog dialog(&paths, control->getExports().getFormats(), 1, 3, true,
                                    [](std::unique_ptr<ExportParameters>) {});
    GtkWindow* win = dialog.getWindow();
    EXPECT_EQ(formatNames(win), (Names{"PDF", "PNG", "SVG", "XOJ", "Xournal++ legacy (shapes as strokes)"}));
    EXPECT_EQ(adw_combo_row_get_selected(ADW_COMBO_ROW(byId(win, "cbtExportFormat"))), 0U);
    EXPECT_EQ(adw_combo_row_get_selected(ADW_COMBO_ROW(byId(win, "cbBackgroundType"))), 2U);
}

TEST_F(ExportFormatsGtkTest, DialogShowsTheOptionsOfTheFormat) {
    struct Expected {
        Row row;
        bool quality, progressive, backend, ranges;
    };
    for (const bool hasPdf: {false, true}) {
        xoj::popup::ExportDialog dialog(&paths, control->getExports().getFormats(), 1, 3, hasPdf,
                                        [](std::unique_ptr<ExportParameters>) {});
        GtkWindow* win = dialog.getWindow();
        // PDF last: selecting the row that is already selected notifies nothing
        for (const auto& e: {Expected{PNG, true, false, false, true}, Expected{SVG, false, false, false, true},
                             Expected{XOJ, false, false, false, false}, Expected{LEGACY, false, false, false, false},
                             Expected{PDF, false, true, hasPdf, true}}) {
            SCOPED_TRACE(testing::Message() << "row " << e.row << ", pdf background " << hasPdf);
            adw_combo_row_set_selected(ADW_COMBO_ROW(byId(win, "cbtExportFormat")), e.row);
            EXPECT_EQ(gtk_widget_get_visible(byId(win, "cbQuality")), e.quality);
            EXPECT_EQ(gtk_widget_get_visible(byId(win, "sbQualityValue")), e.quality);
            EXPECT_EQ(gtk_widget_get_visible(byId(win, "cbProgressiveMode")), e.progressive);
            EXPECT_EQ(gtk_widget_get_visible(byId(win, "cbtPdfExportBackend")), e.backend);
            EXPECT_TRUE(gtk_widget_get_visible(byId(win, "cbBackgroundType")));
            EXPECT_EQ(gtk_widget_get_sensitive(byId(win, "groupPages")), e.ranges);
            EXPECT_EQ(gtk_widget_get_sensitive(byId(win, "exportPagePickerPane")), e.ranges);
        }
    }
}

TEST_F(ExportFormatsGtkTest, DialogDefaultsAndCancel) {
    auto parameters = parametersFor(PNG);
    ASSERT_TRUE(parameters);
    EXPECT_EQ(parameters->backgroundType, EXPORT_BACKGROUND_ALL);
    EXPECT_FALSE(parameters->progressiveMode);
    EXPECT_EQ(parameters->qualityParameter.getQualityCriterion(), EXPORT_QUALITY_DPI);
    EXPECT_EQ(parameters->qualityParameter.getValue(), 300);
    ASSERT_EQ(parameters->pageRanges.size(), 1U);
    EXPECT_EQ(parameters->pageRanges[0].last, 2U);

    bool called = false;
    xoj::popup::ExportDialog dialog(&paths, control->getExports().getFormats(), 1, 3, false,
                                    [&](std::unique_ptr<ExportParameters>) { called = true; });
    gtk_window_present(dialog.getWindow());
    gtk_window_close(dialog.getWindow());
    runMainLoop(50);
    EXPECT_FALSE(called);
}

TEST_F(ExportFormatsGtkTest, JobWritesPagesAsImages) {
    auto width = parametersFor(PNG, [](GtkWindow* w) {
        adw_combo_row_set_selected(ADW_COMBO_ROW(byId(w, "cbQuality")), EXPORT_QUALITY_WIDTH);
        adw_spin_row_set_value(ADW_SPIN_ROW(byId(w, "sbQualityValue")), 100);
        adw_combo_row_set_selected(ADW_COMBO_ROW(byId(w, "cbBackgroundType")), EXPORT_BACKGROUND_NONE);
    });
    EXPECT_EQ(exportTo(dir / "a.png", std::move(width)), "");
    EXPECT_EQ(files(), (Names{"a-1.png", "a-2.png", "a-3.png"}));
    GdkPixbuf* pix = gdk_pixbuf_new_from_file((dir / "a-1.png").string().c_str(), nullptr);
    ASSERT_NE(pix, nullptr);
    EXPECT_EQ(gdk_pixbuf_get_width(pix), 100);
    EXPECT_EQ(gdk_pixbuf_get_height(pix), 130);
    EXPECT_TRUE(gdk_pixbuf_get_has_alpha(pix));
    EXPECT_EQ(gdk_pixbuf_read_pixels(pix)[3], 0) << "transparent without a background";
    g_object_unref(pix);

    auto current = parametersFor(
            SVG, [](GtkWindow* w) { gtk_check_button_set_active(GTK_CHECK_BUTTON(byId(w, "rdRangeCurrent")), true); });
    EXPECT_EQ(exportTo(dir / "b.svg", std::move(current)), "");
    EXPECT_EQ(head(dir / "b.svg", 5), "<?xml");
}

TEST_F(ExportFormatsGtkTest, JobWritesPdf) {
    auto pages =
            parametersFor(PDF, [](GtkWindow* w) { gtk_editable_set_text(GTK_EDITABLE(byId(w, "txtPages")), "2-"); });
    EXPECT_EQ(exportTo(dir / "a.pdf", std::move(pages)), "");
    DocumentHandler handler;
    Document result(&handler);
    ASSERT_TRUE(result.readPdf(dir / "a.pdf", true, false));
    EXPECT_EQ(result.getPageCount(), 2U);
}

/// The whole document whatever the range, in one gzip file
TEST_F(ExportFormatsGtkTest, JobWritesTheOldFormats) {
    const auto currentPage = [](GtkWindow* w) {
        gtk_check_button_set_active(GTK_CHECK_BUTTON(byId(w, "rdRangeCurrent")), true);
    };
    for (const auto [row, name]: {std::pair{XOJ, "a.xoj"}, std::pair{LEGACY, "b.xopp"}}) {
        EXPECT_EQ(exportTo(dir / name, parametersFor(row, currentPage)), "") << name;
        const std::string xml = readGz(dir / name);
        size_t pages = 0;
        for (size_t at = xml.find("<page "); at != std::string::npos; at = xml.find("<page ", at + 1)) {
            ++pages;
        }
        EXPECT_EQ(pages, 3U) << name;
        EXPECT_EQ(xml.find("Xournal document (Compatibility)") != std::string::npos, row == XOJ) << name;
    }
}

TEST_F(ExportFormatsGtkTest, JobShowsTheErrorOfTheFormat) {
    const fs::path missing = dir / "no" / "such";
    for (const auto [row, name]: {std::pair{PNG, "a.png"}, std::pair{SVG, "a.svg"}, std::pair{PDF, "a.pdf"}}) {
        const std::string message = exportTo(missing / name, parametersFor(row));
        EXPECT_EQ(message.rfind("The folder ", 0), 0U) << message;
        EXPECT_NE(message.find("does not exist"), std::string::npos) << message;
    }
    for (const auto [row, name]: {std::pair{XOJ, "a.xoj"}, std::pair{LEGACY, "a.xopp"}}) {
        const std::string message = exportTo(missing / name, parametersFor(row));
        EXPECT_EQ(message.rfind("Save file error: ", 0), 0U) << message;
    }
    EXPECT_EQ(files(), Names{});
}

TEST_F(ExportFormatsGtkTest, PdfExportDoesNotOverwriteTheBackgroundPdf) {
    const std::string refusal = "Do not overwrite the background PDF! This will cause errors!";

    // Linked, and attached in the form of a .xoj or an old .xopp (a file next to the document)
    for (const auto [name, attach]:
         {std::pair{"linked.pdf", false}, std::pair{"doc.xoj.bg.pdf", true}, std::pair{"doc.xopp.bg_2.pdf", true}}) {
        SCOPED_TRACE(name);
        useBackgroundPdf(dir / name, attach);
        const auto before = fs::file_size(dir / name);
        EXPECT_EQ(exportTo(dir / name, parametersFor(PDF)), refusal);
        EXPECT_EQ(exportPdf(dir / name), refusal);
        EXPECT_EQ(fs::file_size(dir / name), before);
    }

    // Any other name is fine
    EXPECT_EQ(exportTo(dir / "copy.pdf", parametersFor(PDF)), "");
    EXPECT_TRUE(fs::exists(dir / "copy.pdf"));
}

TEST_F(ExportFormatsGtkTest, PdfExportReplacesTheOriginalOfAnEmbeddedPdf) {
    // Saving embeds a linked PDF in the document, which keeps the path of the file it was linked to
    useBackgroundPdf(dir / "source.pdf", false);
    Document* doc = control->getDocument();
    SaveHandler save;
    save.prepareSave(doc, dir / "doc.xopp");
    save.saveTo(dir / "doc.xopp");
    ASSERT_EQ(save.getErrorMessage(), "");
    save.updateDocumentInfo(doc);
    ASSERT_TRUE(doc->isAttachPdf());
    const auto embedded = *doc->getPdfBytes();

    // By "Export as PDF" and by "Export as..."
    std::ofstream(dir / "source.pdf") << "the original";
    EXPECT_EQ(exportPdf(dir / "source.pdf"), "");
    EXPECT_EQ(head(dir / "source.pdf", 5), "%PDF-");
    std::ofstream(dir / "source.pdf") << "the original";
    EXPECT_EQ(exportTo(dir / "source.pdf", parametersFor(PDF)), "");
    EXPECT_EQ(head(dir / "source.pdf", 5), "%PDF-");

    // The notebook goes on with its own copy of the original
    EXPECT_TRUE(*doc->getPdfBytes() == embedded);
    EXPECT_EQ(doc->getPdfPageCount(), 2U);
    SaveHandler again;
    again.prepareSave(doc, dir / "again.xopp");
    again.saveTo(dir / "again.xopp");
    EXPECT_EQ(again.getErrorMessage(), "");
}

/// What a new format takes: a class and its registration. The dialog and the job need no change.
class PageCountFormat: public xoj::exporting::ExportFormat {
public:
    const char* getId() const override { return "page-count"; }
    const char* getName() const override { return "Page count"; }
    const xoj::FileType& getFileType() const override {
        static constexpr xoj::FileType type = {"txt", "text/plain", "Text files"};
        return type;
    }
    xoj::exporting::ExportCapabilities getCapabilities() const override {
        return {.pageRanges = true, .imageQuality = true};
    }
    std::string run(Control* control, const OutputSource& source, const fs::path& target,
                    const ExportParameters& parameters, ProgressListener&) const override {
        size_t pages = 0;
        for (const auto& range: parameters.pageRanges) {
            pages += range.last - range.first + 1;
        }
        std::ofstream(target) << pages << " at " << parameters.qualityParameter.getValue();
        return {};
    }
};

TEST_F(ExportFormatsGtkTest, ARegisteredFormatIsOfferedAndRun) {
    auto& formats = control->getExports().getFormats();
    const auto registration = formats.add(std::make_shared<PageCountFormat>());
    ASSERT_NE(formats.find("page-count"), nullptr);
    EXPECT_EQ(formats.find("no-such-format"), nullptr);

    std::unique_ptr<ExportParameters> parameters;
    {
        xoj::popup::ExportDialog dialog(&paths, formats, 2, 3, true,
                                        [&](std::unique_ptr<ExportParameters> p) { parameters = std::move(p); });
        GtkWindow* win = dialog.getWindow();
        ASSERT_EQ(formatNames(win).size(), 6U);
        adw_combo_row_set_selected(ADW_COMBO_ROW(byId(win, "cbtExportFormat")), 5);
        EXPECT_TRUE(gtk_widget_get_visible(byId(win, "cbQuality")));
        EXPECT_FALSE(gtk_widget_get_visible(byId(win, "cbProgressiveMode")));
        EXPECT_FALSE(gtk_widget_get_visible(byId(win, "cbtPdfExportBackend")));
        EXPECT_TRUE(gtk_widget_get_sensitive(byId(win, "groupPages")));
        gtk_editable_set_text(GTK_EDITABLE(byId(win, "txtPages")), "2-3");
        gtk_window_present(win);
        runMainLoop(20);
        g_signal_emit_by_name(byId(win, "btOk"), "clicked");
        runMainLoop(20);
    }
    ASSERT_TRUE(parameters);
    EXPECT_STREQ(parameters->format->getFileType().extension, "txt");
    EXPECT_EQ(exportTo(dir / "count.txt", std::move(parameters)), "");
    EXPECT_EQ(head(dir / "count.txt", 20), "2 at 300");
}

/// Through Control: the dialog, then the file chooser with the name, extension and filter of the format
TEST_F(ExportFormatsGtkTest, FileChooserSuggestsNameAndFilterOfTheFormat) {
    struct Expected {
        Row row;
        const char* extension;
        const char* filter;
    };
    for (const auto& e: {Expected{PDF, ".pdf", "PDF files"}, Expected{PNG, ".png", "PNG graphics"},
                         Expected{SVG, ".svg", "SVG graphics"}, Expected{XOJ, ".xoj", "Xournal files"},
                         Expected{LEGACY, ".xopp", "Xournal++ files"}}) {
        SCOPED_TRACE(e.extension);
        control->exportAs();
        runMainLoop();
        GtkWindow* dialog = findToplevel([](GtkWidget* w) {
            return ADW_IS_WINDOW(w) && g_strcmp0(gtk_window_get_title(GTK_WINDOW(w)), "Export") == 0;
        });
        ASSERT_NE(dialog, nullptr);
        adw_combo_row_set_selected(ADW_COMBO_ROW(byId(dialog, "cbtExportFormat")), e.row);
        g_signal_emit_by_name(byId(dialog, "btOk"), "clicked");

        GtkWindow* chooser = nullptr;
        ASSERT_TRUE(waitFor([&] {
            chooser = findToplevel([](GtkWidget* w) { return GTK_IS_FILE_CHOOSER(w); });
            return chooser != nullptr;
        }));
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        char* name = gtk_file_chooser_get_current_name(GTK_FILE_CHOOSER(chooser));
        ASSERT_NE(name, nullptr);
        EXPECT_EQ(fs::path(name).extension().string(), e.extension) << name;
        g_free(name);
        GtkFileFilter* filter = gtk_file_chooser_get_filter(GTK_FILE_CHOOSER(chooser));
        ASSERT_NE(filter, nullptr);
        EXPECT_STREQ(gtk_file_filter_get_name(filter), e.filter);

        // Cancelling exports nothing
        gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_CANCEL);
        G_GNUC_END_IGNORE_DEPRECATIONS
        runMainLoop();
        EXPECT_FALSE(gtk_widget_get_visible(window->get("statusbar")));
    }
    EXPECT_EQ(files(), Names{});
}

GtkWidget* findByType(GtkWidget* root, const char* type) {
    if (g_strcmp0(G_OBJECT_TYPE_NAME(root), type) == 0) {
        return root;
    }
    for (GtkWidget* c = gtk_widget_get_first_child(root); c; c = gtk_widget_get_next_sibling(c)) {
        if (GtkWidget* found = findByType(c, type)) {
            return found;
        }
    }
    return nullptr;
}

/// GTK still removes buttons from the path bar when the dialog was closed while it looked up the names of the folders
TEST_F(ExportFormatsGtkTest, aFileChooserClosedAtOnceKeepsItsPathBar) {
    // Closed at different points of the lookup
    for (int iterations = 0; iterations < 30; ++iterations) {
        control->exportAsPdf();
        GtkWindow* chooser = nullptr;
        ASSERT_TRUE(waitFor([&] {
            chooser = findToplevel([](GtkWidget* w) { return GTK_IS_FILE_CHOOSER(w); });
            return chooser != nullptr;
        }));
        for (int i = 0; i < iterations; ++i) {
            g_main_context_iteration(nullptr, false);
        }
        GtkWidget* pathBar = findByType(GTK_WIDGET(chooser), "GtkPathBar");
        ASSERT_NE(pathBar, nullptr) << "GTK has another path bar now: see keepClosedChoosersUntilReported()";
        GtkWidget* buttons = findByType(pathBar, "GtkBox");
        ASSERT_NE(buttons, nullptr);
        gpointer keptBar = pathBar;
        gpointer keptButtons = buttons;
        g_object_add_weak_pointer(G_OBJECT(pathBar), &keptBar);
        g_object_add_weak_pointer(G_OBJECT(buttons), &keptButtons);

        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_dialog_response(GTK_DIALOG(chooser), GTK_RESPONSE_CANCEL);
        G_GNUC_END_IGNORE_DEPRECATIONS
        runMainLoop();
        ASSERT_NE(keptBar, nullptr);
        ASSERT_NE(keptButtons, nullptr);
        g_object_remove_weak_pointer(G_OBJECT(pathBar), &keptBar);
        g_object_remove_weak_pointer(G_OBJECT(buttons), &keptButtons);
    }
}

}  // namespace
