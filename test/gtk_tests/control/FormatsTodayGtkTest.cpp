/*
 * Xournal++
 *
 * How files are opened, dropped and exported today: written before the formats of plugins change it. Where a test says
 * "a fault", the behaviour is only written down.
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <adwaita.h>
#include <cairo.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "control/RecentManager.h"
#include "control/exportformat/ExportFormat.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/CustomExportJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/XournalScheduler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"

#include "ToolFixture.h"
#include "WaitFor.h"

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {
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

/// Heading and body of the open message, which is closed; "" if there is none
std::string takeDialog() {
    AdwMessageDialog* dialog = openDialog();
    if (!dialog) {
        return "";
    }
    const char* heading = adw_message_dialog_get_heading(dialog);
    const char* body = adw_message_dialog_get_body(dialog);
    std::string text = std::string(heading ? heading : "") + "\n" + (body ? body : "");
    gtk_window_destroy(GTK_WINDOW(dialog));
    return text;
}

std::string content(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void writePng(const fs::path& file) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 30);
    ASSERT_EQ(cairo_surface_write_to_png(surface, file.string().c_str()), CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(surface);
}

class FormatsToday: public ToolFixture, public ::testing::Test {
protected:
    void SetUp() override {
        ToolFixture::setUp();
        while (takeDialog() != "") {}
        gchar* tmp = g_dir_make_tmp("xoj-formats-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
    }
    void TearDown() override {
        while (takeDialog() != "") {}
        ToolFixture::tearDown();
        std::error_code ec;
        fs::permissions(dir / "locked", fs::perms::owner_all, ec);
        fs::remove_all(dir, ec);
    }

    size_t pageCount() { return control->getDocument()->getPageCount(); }
    void addPages(size_t total) {
        edit([&](const DocumentWrite& write) {
            while (control->getDocument()->getPageCount() < total) {
                control->getDocument()->addPage(write, std::make_shared<XojPage>(100.0, 100.0));
            }
        });
    }

    std::unique_ptr<ExportParameters> parameters(const char* id, size_t lastPage = 0) {
        const auto* format = xoj::exporting::ExportFormatRegistry::builtin().find(id);
        EXPECT_NE(format, nullptr) << id;
        return std::make_unique<ExportParameters>(ExportParameters{false,
                                                                   EXPORT_BACKGROUND_ALL,
                                                                   PdfExportBackend::DEFAULT,
                                                                   {EXPORT_QUALITY_DPI, 20},
                                                                   {{0, lastPage}},
                                                                   format});
    }

    std::string exportNow(const char* id, const fs::path& target, size_t lastPage = 0) {
        const auto params = parameters(id, lastPage);
        const OutputSource source = control->handToOutput();
        return params->format->run(control.get(), source, target, *params);
    }

    /// The document saved as its own file
    fs::path saveAsOwn(const char* name) {
        const fs::path file = dir / name;
        SaveHandler handler;
        {
            std::shared_lock lock(*control->getDocument());
            handler.prepareSave(control->getDocument(), file);
        }
        handler.saveTo(file);
        EXPECT_EQ(handler.getErrorMessage(), "");
        control->getDocument()->setFilepath(file);
        return file;
    }

    /// Opens through the opener, as File, Open and the command line do after their questions
    bool open(const fs::path& file) {
        bool done = false;
        bool opened = false;
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(file, false, -1, [&](bool ok) {
            opened = ok;
            done = true;
        });
        EXPECT_TRUE(waitFor([&] { return done; }));
        pump();
        return opened;
    }

    /// As GTK hands over files which are dropped on the window
    void drop(const std::vector<fs::path>& files) {
        GtkWidget* windowWidget = GTK_WIDGET(control->getGtkWindow());
        GListModel* controllers = gtk_widget_observe_controllers(windowWidget);
        GtkDropTarget* target = nullptr;
        for (guint i = 0; i < g_list_model_get_n_items(controllers); i++) {
            auto* c = static_cast<GObject*>(g_list_model_get_item(controllers, i));
            if (GTK_IS_DROP_TARGET(c)) {
                target = GTK_DROP_TARGET(c);
            }
            g_object_unref(c);
        }
        g_object_unref(controllers);
        ASSERT_NE(target, nullptr);

        std::vector<GFile*> gfiles;
        for (const auto& file: files) {
            gfiles.push_back(g_file_new_for_path(file.string().c_str()));
        }
        GValue value = G_VALUE_INIT;
        g_value_init(&value, GDK_TYPE_FILE_LIST);
        g_value_take_boxed(&value, gdk_file_list_new_from_array(gfiles.data(), static_cast<int>(gfiles.size())));
        gboolean accepted = FALSE;
        g_signal_emit_by_name(target, "drop", &value, 10.0, 10.0, &accepted);
        g_value_unset(&value);
        for (GFile* f: gfiles) {
            g_object_unref(f);
        }
        EXPECT_TRUE(accepted);
    }

    fs::path dir;
};
}  // namespace

// A fault (F-5): a file with an unknown ending is given to the reader of notebooks
TEST_F(FormatsToday, anUnknownEndingIsReadAsANotebookAndRefused) {
    std::ofstream(dir / "lab.md") << "# Lab\n";
    const size_t before = pageCount();
    EXPECT_FALSE(open(dir / "lab.md"));
    const std::string message = takeDialog();
    EXPECT_NE(message.find("lab.md"), std::string::npos) << message;
    EXPECT_EQ(pageCount(), before);
    EXPECT_TRUE(control->getDocument()->getFilepath().empty());
}

// A fault (F-5): a drop takes pictures only, and says so of any other file
TEST_F(FormatsToday, aDroppedFileWhichIsNoPictureIsRefusedAsOne) {
    std::ofstream(dir / "lab.md") << "# Lab\n";
    std::ofstream(dir / "lecture.pdf") << "%PDF-1.4\n";
    std::ofstream(dir / "other.xopp") << "<xournal/>";
    for (const char* name: {"lab.md", "lecture.pdf", "other.xopp"}) {
        SCOPED_TRACE(name);
        const size_t elements = elementCount();
        drop({dir / name});
        ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
        const std::string message = takeDialog();
        EXPECT_NE(message.find("not a supported or readable image"), std::string::npos) << message;
        EXPECT_EQ(elementCount(), elements);
        EXPECT_TRUE(control->getDocument()->getFilepath().empty());
    }
}

// A fault (F-5): the drop does not ask whether a job holds the document
TEST_F(FormatsToday, aDropWhileAJobRunsChangesTheDocument) {
    writePng(dir / "picture.png");
    const size_t elements = elementCount();
    control->block("a job");
    drop({dir / "picture.png"});
    EXPECT_TRUE(waitFor([&] {
        control->clearSelectionEndText();
        return elementCount() == elements + 1;
    }));
    control->unblock("a job");
}

TEST_F(FormatsToday, anOpenedPictureGivesAnUnsavedDocumentAndNoRecentFile) {
    writePng(dir / "photo.png");
    GtkRecentManager* recent = gtk_recent_manager_get_default();
    ASSERT_TRUE(open(dir / "photo.png"));
    Document* doc = control->getDocument();
    EXPECT_TRUE(doc->getFilepath().empty());
    EXPECT_EQ(doc->getMadeFrom(), dir / "photo.png");
    EXPECT_STREQ(gtk_window_get_title(control->getGtkWindow()), "Unsaved Document - Xournal++");
    EXPECT_EQ(doc->createSaveFoldername(fs::temp_directory_path()), dir);
    EXPECT_EQ(doc->createSaveFilename(Document::XOPP, u8"%F-Note", u8"").stem(), "photo");
    gchar* uri = g_filename_to_uri((dir / "photo.png").string().c_str(), nullptr, nullptr);
    EXPECT_FALSE(xoj::test::waitFor([&] { return gtk_recent_manager_has_item(recent, uri); }, 2));
    g_free(uri);
}

// What the Open dialog shows as "Supported files": F-5 adds the endings of plugins
TEST_F(FormatsToday, theFilterOfSupportedFiles) {
    GListStore* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    xoj::addFilterSupported(filters);
    auto* filter = GTK_FILE_FILTER(g_list_model_get_item(G_LIST_MODEL(filters), 0));
    EXPECT_STREQ(gtk_file_filter_get_name(filter), "Supported files");
    GVariant* variant = gtk_file_filter_to_gvariant(filter);
    gchar* text = g_variant_print(variant, FALSE);
    const std::string rules = text;
    g_free(text);
    g_variant_unref(variant);
    for (const char* expected: {"application/pdf", "application/x-xopp", "application/x-xopt", "[mM][oO][jJ]"}) {
        EXPECT_NE(rules.find(expected), std::string::npos) << expected << " " << rules;
    }
    EXPECT_EQ(rules.find("png"), std::string::npos) << rules;
    g_object_unref(filter);
    g_object_unref(filters);
}

// A fault (F-1): the notebook's own file is replaced by a picture of its first page
TEST_F(FormatsToday, anExportOverTheOwnNotebookReplacesIt) {
    const fs::path own = saveAsOwn("own.xopp");
    const std::string before = content(own);
    for (const char* id: {"png", "pdf"}) {
        SCOPED_TRACE(id);
        std::ofstream(own, std::ios::binary | std::ios::trunc) << before;
        EXPECT_EQ(exportNow(id, own), "");
        EXPECT_NE(content(own), before);
    }
}

// A fault (F-1): the file the notebook was made from is replaced without a word of what is lost
TEST_F(FormatsToday, anExportOverTheSourceAsksNothingMore) {
    std::ofstream(dir / "lab.md") << "# Lab\n";
    control->getDocument()->setMadeFrom(dir / "lab.md");
    CustomExportJob::start(control.get(), dir / "lab.md", parameters("png"));
    EXPECT_TRUE(waitFor([&] { return content(dir / "lab.md") != "# Lab\n"; }));
    EXPECT_EQ(openDialog(), nullptr);
}

#ifndef _WIN32
// A fault (F-1): the pictures are replaced one after the other, so a failure in the middle leaves old and new ones
TEST_F(FormatsToday, aFailedThirdReplacementLeavesTheFirstTwoNew) {
    if (geteuid() == 0) {
        GTEST_SKIP() << "root writes into read-only folders";
    }
    addPages(3);
    fs::create_directory(dir / "locked");
    std::ofstream(dir / "locked" / "real.png") << "old 3";
    std::ofstream(dir / "out-1.png") << "old 1";
    std::ofstream(dir / "out-2.png") << "old 2";
    fs::create_symlink(dir / "locked" / "real.png", dir / "out-3.png");
    fs::permissions(dir / "locked", fs::perms::owner_read | fs::perms::owner_exec);

    EXPECT_NE(exportNow("png", dir / "out.png", 2), "");
    EXPECT_NE(content(dir / "out-1.png"), "old 1");
    EXPECT_NE(content(dir / "out-2.png"), "old 2");
    EXPECT_EQ(content(dir / "locked" / "real.png"), "old 3");
}
#endif

// F-4a gives the running export a Cancel button and a question at this moment; today it waits silently
TEST_F(FormatsToday, closingDuringAnExportWaitsForItWithoutAWord) {
    auto* job = new CustomExportJob(control.get(), dir / "out.png", parameters("png"));
    bool closed = false;
    control->getDocumentCloser().close([&](bool) { closed = true; }, false, true, true);
    pump();
    EXPECT_FALSE(closed);
    EXPECT_EQ(openDialog(), nullptr);
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    EXPECT_TRUE(waitFor([&] { return closed; }));
    EXPECT_TRUE(fs::exists(dir / "out.png"));
}
