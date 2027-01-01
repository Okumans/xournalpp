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
#include <cairo-pdf.h>
#include <cairo.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "control/ExportHelper.h"
#include "control/RecentManager.h"
#include "control/exportformat/ExportFormat.h"
#include "control/exportformat/XojExportFormat.h"
#include "control/files/DocumentCloser.h"
#include "control/files/DocumentOpener.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/ProgressListener.h"
#include "control/jobs/XournalScheduler.h"
#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "gui/dialog/FileChooserFiltersHelper.h"
#include "model/DocumentWrite.h"
#include "model/XojPage.h"

#include "ExportStart.h"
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

void respond(GtkResponseType response) { adw_message_dialog_response(openDialog(), std::to_string(response).c_str()); }

void writePdf(const fs::path& file) {
    cairo_surface_t* surface = cairo_pdf_surface_create(file.string().c_str(), 200, 200);
    cairo_t* cr = cairo_create(surface);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
}

/// A notebook of old Xournal, or one of today which ends too early
void writeNotebook(const fs::path& file, bool oldXournal) {
    std::ofstream(file) << "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal "
                        << (oldXournal ? "version=\"0.4.8\"" : "creator=\"test\" fileversion=\"4\"")
                        << "><page width=\"200\" height=\"200\"><background type=\"solid\" color=\"#ffffffff\" "
                           "style=\"plain\"/><layer/></page>"
                        << (oldXournal ? "</xournal>\n" : "");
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
        const auto format = control->getExports().getFormats().find(id);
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
        DummyProgressListener progress;
        return params->format->run(control.get(), source, target, *params, progress);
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

TEST_F(FormatsToday, noExportReplacesTheOwnNotebook) {
    const fs::path own = saveAsOwn("own.xopp");
    const std::string before = content(own);
    const std::string sentence = "This is the notebook itself. Choose another name.";
    for (const auto& format: control->getExports().getFormats().getFormats()) {
        SCOPED_TRACE(format->getId());
        EXPECT_EQ(exportNow(format->getId(), own), sentence);
        EXPECT_EQ(content(own), before);
    }

    // As the menu does, and through a link
    control->getExports().askAndStart(own, xoj::test::exportParameters(control.get(), "pdf"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_NE(takeDialog().find(sentence), std::string::npos);
    EXPECT_EQ(content(own), before);

    // As the command line and app.export do
    const OutputSource source = control->handToOutput();
    EXPECT_THROW(ExportHelper::exportPdf(source, own, nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                         PdfExportBackend::DEFAULT),
                 std::invalid_argument);
    EXPECT_THROW(ExportHelper::exportImg(source, own, nullptr, nullptr, 20, -1, -1, EXPORT_BACKGROUND_ALL),
                 std::runtime_error);
    EXPECT_EQ(content(own), before);
#ifndef _WIN32
    fs::create_symlink(own, dir / "link.png");
    EXPECT_EQ(exportNow("png", dir / "link.png"), sentence);
    EXPECT_EQ(content(own), before);
#endif
}

TEST_F(FormatsToday, anExportOverTheSourceAsksFirst) {
    std::ofstream(dir / "lab.md") << "# Lab\n";
    control->getDocument()->setMadeFrom(dir / "lab.md");

    control->getExports().askAndStart(dir / "lab.md", parameters("png"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_STREQ(adw_message_dialog_get_body(openDialog()),
                 "\"lab.md\" is the file this notebook was made from. This export will replace it.");
    respond(GTK_RESPONSE_CANCEL);
    pump();
    EXPECT_EQ(content(dir / "lab.md"), "# Lab\n");

    control->getExports().askAndStart(dir / "lab.md", parameters("png"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    respond(GTK_RESPONSE_OK);
    EXPECT_TRUE(waitFor([&] { return content(dir / "lab.md") != "# Lab\n"; }));
}

TEST_F(FormatsToday, anExportOverTheOriginalOfTheNotebooksPdfAsksFirst) {
    writePdf(dir / "lecture.pdf");
    const std::string before = content(dir / "lecture.pdf");
    ASSERT_TRUE(open(dir / "lecture.pdf"));

    control->getExports().askAndStart(dir / "lecture.pdf", xoj::test::exportParameters(control.get(), "pdf"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_STREQ(adw_message_dialog_get_body(openDialog()),
                 "\"lecture.pdf\" is the original PDF which you opened. This export will replace it. The original "
                 "cannot be brought back.");
    respond(GTK_RESPONSE_CANCEL);
    pump();
    EXPECT_EQ(content(dir / "lecture.pdf"), before);

    control->getExports().askAndStart(dir / "lecture.pdf", xoj::test::exportParameters(control.get(), "pdf"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    respond(GTK_RESPONSE_OK);
    EXPECT_TRUE(waitFor([&] { return content(dir / "lecture.pdf") != before; }));
}

// A PDF which the notebook only links to is shown from the file: it stays refused, and nothing is asked
TEST_F(FormatsToday, aLinkedBackgroundPdfIsRefusedWithoutAQuestion) {
    writePdf(dir / "lecture.pdf");
    const std::string before = content(dir / "lecture.pdf");
    ASSERT_TRUE(control->getDocument()->readPdf(dir / "lecture.pdf", true, false));
    control->getExports().askAndStart(dir / "lecture.pdf", xoj::test::exportParameters(control.get(), "pdf"));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_NE(takeDialog().find("background PDF"), std::string::npos);
    EXPECT_EQ(content(dir / "lecture.pdf"), before);
}

// The source among the numbered pictures, which the file chooser did not show, with other files in the way
TEST_F(FormatsToday, oneQuestionSaysBothThatTheSourceAndThatOtherFilesAreReplaced) {
    addPages(3);
    std::ofstream(dir / "out-2.png") << "the source";
    std::ofstream(dir / "out-3.png") << "other";
    control->getDocument()->setMadeFrom(dir / "out-2.png");
    control->getExports().askAndStart(dir / "out.png", parameters("png", 2));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_STREQ(adw_message_dialog_get_body(openDialog()),
                 "\"out-2.png\" is the file this notebook was made from. This export will replace it.\n"
                 "1 other file of this export will be replaced too.");
    EXPECT_EQ(adw_message_dialog_get_response_appearance(openDialog(), std::to_string(GTK_RESPONSE_OK).c_str()),
              ADW_RESPONSE_DESTRUCTIVE);
    respond(GTK_RESPONSE_CANCEL);
    pump();
    EXPECT_EQ(content(dir / "out-2.png"), "the source");
    EXPECT_FALSE(fs::exists(dir / "out-1.png"));
}

#ifndef _WIN32
TEST_F(FormatsToday, aPictureWhichCannotBeReplacedLeavesAllTheOldOnes) {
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
    EXPECT_EQ(content(dir / "out-1.png"), "old 1");
    EXPECT_EQ(content(dir / "out-2.png"), "old 2");
    EXPECT_EQ(content(dir / "locked" / "real.png"), "old 3");
    size_t files = 0;
    for ([[maybe_unused]] const auto& entry: fs::directory_iterator(dir)) {
        ++files;
    }
    EXPECT_EQ(files, 4U) << "no temporary or kept file";
}
#endif

// A notebook of old Xournal, or one which was read only in part, does not become the notebook's file: it is its source
TEST_F(FormatsToday, anExportOverANotebookWhichDidNotBecomeTheFileAsksFirst) {
    for (const bool oldXournal: {true, false}) {
        SCOPED_TRACE(oldXournal ? "old Xournal" : "read in part");
        const fs::path file = dir / (oldXournal ? "old.xoj" : "torn.xopp");
        writeNotebook(file, oldXournal);
        const std::string before = content(file);
        ASSERT_TRUE(open(file));
        EXPECT_EQ(takeDialog().find("errors while loading") != std::string::npos, !oldXournal);
        Document* doc = control->getDocument();
        // As today: no file of its own, and neither the name nor the folder suggested from the file
        EXPECT_TRUE(doc->getFilepath().empty());
        EXPECT_TRUE(doc->getMadeFrom().empty());
        EXPECT_NE(doc->createSaveFilename(Document::XOPP, u8"Note", u8"").stem(), file.stem());
        EXPECT_STREQ(gtk_window_get_title(control->getGtkWindow()), "Unsaved Document - Xournal++");

        control->getExports().askAndStart(file, parameters("png"));
        ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
        std::string expected = "\"" + file.filename().string() +
                               "\" is the file this notebook was made from. This export will replace it.";
        if (!oldXournal) {
            expected += " What Xournal++ could not read from it will be lost.";
        }
        EXPECT_EQ(adw_message_dialog_get_body(openDialog()), expected);
        takeDialog();
        pump();
        EXPECT_EQ(content(file), before);
    }
}

// The command line and app.export go this way: nobody can be asked
TEST_F(FormatsToday, whereNobodyCanBeAskedTheSourceIsNotReplaced) {
    writeNotebook(dir / "old.xoj", true);
    const std::string before = content(dir / "old.xoj");
    LoadHandler loader;  // Without a list of errors, as on the command line
    auto loaded = loader.loadDocument(dir / "old.xoj");
    const OutputSource headless = OutputSource::headless(*loaded);
    EXPECT_THROW(ExportHelper::exportPdf(headless, dir / "old.xoj", nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                         PdfExportBackend::DEFAULT),
                 std::invalid_argument);
    EXPECT_EQ(content(dir / "old.xoj"), before);
#ifndef _WIN32
    fs::create_symlink("old.xoj", dir / "p.png");
    EXPECT_THROW(ExportHelper::exportImg(headless, dir / "p.png", nullptr, nullptr, 20, -1, -1, EXPORT_BACKGROUND_ALL),
                 std::runtime_error);
    EXPECT_EQ(content(dir / "old.xoj"), before);
#endif

    // app.export over the original of the PDF
    writePdf(dir / "lecture.pdf");
    const std::string pdf = content(dir / "lecture.pdf");
    ASSERT_TRUE(open(dir / "lecture.pdf"));
    const OutputSource source = control->handToOutput();
    try {
        ExportHelper::exportPdf(source, dir / "lecture.pdf", nullptr, nullptr, EXPORT_BACKGROUND_ALL, false,
                                PdfExportBackend::DEFAULT);
        FAIL() << "replaced";
    } catch (const std::invalid_argument& e) {
        EXPECT_NE(std::string(e.what()).find("\"lecture.pdf\" is the original PDF"), std::string::npos) << e.what();
    }
    EXPECT_EQ(content(dir / "lecture.pdf"), pdf);
}

// A restored autosave is the program's own file: nothing of the user would be lost
TEST_F(FormatsToday, aRestoredAutosaveIsNoSource) {
    writeNotebook(dir / "autosave.xoj", true);
    bool done = false;
    control->getDocumentOpener().openXoppFile(dir / "autosave.xoj", -1, [&](bool) { done = true; }, fs::path{});
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_TRUE(control->getDocument()->getReadFrom().empty());
}

// The user is not asked about what is refused afterwards
TEST_F(FormatsToday, theNotebookAmongNumberedPicturesIsRefusedWithoutAQuestion) {
    addPages(3);
    std::ofstream(dir / "out-1.png") << "other";
    saveAsOwn("out-3.png");
    control->getExports().askAndStart(dir / "out.png", parameters("png", 2));
    ASSERT_TRUE(waitFor([] { return openDialog() != nullptr; }));
    EXPECT_NE(takeDialog().find("This is the notebook itself."), std::string::npos);
    pump();
    EXPECT_EQ(openDialog(), nullptr);
    EXPECT_EQ(content(dir / "out-1.png"), "other");
}

TEST_F(FormatsToday, theNotebooksNameIsKeptAlsoWhenItsFileIsGoneOrOutOfReach) {
    const fs::path own = saveAsOwn("own.xopp");
    fs::remove(own);
    EXPECT_EQ(exportNow("png", own), "This is the notebook itself. Choose another name.");
    EXPECT_FALSE(fs::exists(own));
#ifndef _WIN32
    if (geteuid() != 0) {
        fs::create_directory(dir / "locked");
        control->getDocument()->setFilepath(dir / "locked" / "own.xopp");
        fs::permissions(dir / "locked", fs::perms::none);
        std::ofstream(dir / "there.png") << "there";
        EXPECT_NE(exportNow("png", dir / "there.png").find("Could not check"), std::string::npos);
        EXPECT_EQ(content(dir / "there.png"), "there");
        // A new file is no danger: the way out stays
        EXPECT_EQ(exportNow("png", dir / "new.png"), "");
    }
#endif
}

// .xoj and the legacy .xopp replace as a save does: the sentence is the same
TEST_F(FormatsToday, anXmlExportSaysThatItsTargetIsOpenElsewhere) {
    class Held: public xoj::exporting::XojExportFormat {
        xoj::util::ReplacementSet::Operations operations() const override {
            auto held = xoj::util::ReplacementSet::Operations::standard();
            held.rename = [](const fs::path&, const fs::path&) { return false; };
            held.openElsewhere = [](const fs::path&) { return true; };
            return held;
        }
    } format;
    std::ofstream(dir / "notes.xoj") << "old";
    const auto params = parameters("xoj");
    const OutputSource source = control->handToOutput();
    DummyProgressListener progress;
    EXPECT_EQ(format.run(control.get(), source, dir / "notes.xoj", *params, progress),
              "\"notes.xoj\" is open in another program.");
    EXPECT_EQ(content(dir / "notes.xoj"), "old");
}

TEST_F(FormatsToday, closingDuringAnExportAsksWhetherToWait) {
    xoj::test::startExport(control.get(), dir / "out.png", parameters("png"));
    bool closed = false;
    control->getDocumentCloser().close([&](bool) { closed = true; }, false, true, true);
    ASSERT_NE(openDialog(), nullptr);
    EXPECT_FALSE(closed);
    EXPECT_EQ(headingOf(openDialog()), "\"out.png\" is still being written");
    // Keep Waiting: closed once the file is there
    EXPECT_TRUE(waitFor([&] { return closed; }));
    EXPECT_TRUE(fs::exists(dir / "out.png"));
    EXPECT_EQ(openDialog(), nullptr) << "the question stayed behind";
}
