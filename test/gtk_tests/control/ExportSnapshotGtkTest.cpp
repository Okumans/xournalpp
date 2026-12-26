/*
 * Xournal++
 *
 * An export writes the document as it was when it was asked for: the canvas takes input while the job waits and writes.
 * The worker is held by a job ahead in the queue
 *
 * @license GNU GPLv2 or later
 */

#include <functional>
#include <memory>
#include <string>

#include <cairo.h>
#include <config-dev.h>  // for PRINT_CONFIG_FILE
#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "../TextEditorTestPeer.h"
#include "control/GtkUnixPrint.h"
#include "control/PrintHandler.h"
#include "control/exportformat/ExportFormatRegistry.h"
#include "control/jobs/CustomExportJob.h"
#include "control/jobs/ExportParameters.h"
#include "control/jobs/PdfExportJob.h"
#include "control/pages/PageController.h"
#include "control/tools/TextEditor.h"
#include "model/LinkTarget.h"
#include "model/Text.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"
#include "util/raii/CStringWrapper.h"
#include "util/raii/GObjectSPtr.h"

#include "HeldWorker.h"
#include "ToolFixture.h"

namespace {

/// Whether something dark is drawn at the point of a page
bool isDark(XojPdfPage& page, double x, double y) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, static_cast<int>(page.getWidth()),
                                                          static_cast<int>(page.getHeight()));
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    page.render(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    const auto* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const auto pixel =
            *reinterpret_cast<const uint32_t*>(data + static_cast<int>(y) * stride + static_cast<int>(x) * 4);
    cairo_surface_destroy(surface);
    return (pixel & 0xffU) < 128 && (pixel >> 8U & 0xffU) < 128;
}

class ExportSnapshotGtk: public ::testing::Test, public ToolFixture {
protected:
    void SetUp() override {
        if (!gtk_init_check() || gdk_display_get_default() == nullptr) {
            GTEST_SKIP() << "Requires a GTK display";
        }
        setUp();
        dir = fs::path(g_get_tmp_dir()) / ("xoj-export-snapshot-" + std::to_string(getpid()));
        fs::create_directories(dir);
    }
    void TearDown() override {
        if (control) {
            releaseWorker();
            tearDown();
            fs::remove_all(dir);
        }
    }

    void holdWorker() {
        held = std::make_unique<HeldWorker>();
        auto* job = new HoldingJob(*held);
        control->getScheduler()->addJob(job, JOB_PRIORITY_URGENT);
        job->unref();
        held->reached.get_future().wait();
    }

    /// Waits for every queued job, and for what they post
    void releaseWorker() {
        if (!held) {
            return;
        }
        held->release.set_value();
        HeldWorker last;
        last.release.set_value();
        auto* job = new HoldingJob(last);
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
        last.reached.get_future().wait();
        pump();
        held.reset();
    }

    /// Asks for a PDF export; it does not start before releaseWorker()
    void askForPdf() {
        holdWorker();
        auto* job = new PdfExportJob(control.get(), dir / "out.pdf");
        control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
        job->unref();
    }

    XojPdfDocument exported() {
        releaseWorker();
        XojPdfDocument pdf;
        GError* error = nullptr;
        EXPECT_TRUE(pdf.load(dir / "out.pdf", "", &error)) << (error ? error->message : "");
        g_clear_error(&error);
        return pdf;
    }

    /// Runs the main loop until the condition holds, for a while at most
    static bool waitFor(const std::function<bool()>& condition) {
        const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (!condition()) {
            if (g_get_monotonic_time() > deadline) {
                return false;
            }
            g_main_context_iteration(nullptr, false);
            g_usleep(1000);
        }
        return true;
    }

    Text* addText(const std::string& text) {
        auto element = std::make_unique<Text>();
        element->setText(text);
        element->getFont().setName("Sans");
        element->getFont().setSize(20);
        element->move(100, 400);
        Text* ptr = element.get();
        page->getSelectedLayer()->addElement(std::move(element));
        page->firePageChanged();
        return ptr;
    }

    fs::path dir;
    std::unique_ptr<HeldWorker> held;
};

TEST_F(ExportSnapshotGtk, aStrokeSelectedDuringTheExportIsInIt) {
    addStroke(200);
    askForPdf();
    choose(TOOL_SELECT_RECT);
    view->onButtonPressEvent(pos(50, 150));
    view->onMotionNotifyEvent(pos(550, 250));
    view->onButtonReleaseEvent(pos(550, 250));
    pump();
    ASSERT_NE(xournal->getSelection(), nullptr);

    const auto pdf = exported();
    ASSERT_EQ(pdf.getPageCount(), 1U);
    EXPECT_TRUE(isDark(*pdf.getPage(0), 130, 200)) << "the selected stroke is missing";
}

TEST_F(ExportSnapshotGtk, aTextEditedDuringTheExportIsAsItWas) {
    Text* text = addText("before");
    askForPdf();
    view->startText(text->getOrigin().x + 5, text->getOrigin().y + 5);
    TextEditor* editor = control->getTextEditor();
    ASSERT_NE(editor, nullptr);
    gtk_text_buffer_set_text(TextEditorTestPeer::buffer(editor), "after", -1);
    pump();

    const auto pdf = exported();
    ASSERT_EQ(pdf.getPageCount(), 1U);
    EXPECT_FALSE(pdf.getPage(0)->findText("before").empty()) << "the text box being typed in is missing";
    EXPECT_TRUE(pdf.getPage(0)->findText("after").empty()) << "typed after the export was asked for";
}

TEST_F(ExportSnapshotGtk, aPageDeletedDuringTheExportIsInIt) {
    addStroke(200);
    control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), 1, false);
    pump();
    askForPdf();
    Document* doc = control->getDocument();
    doc->lock();
    doc->deletePage(0);
    doc->unlock();
    control->firePageDeleted(0);

    const auto pdf = exported();
    ASSERT_EQ(pdf.getPageCount(), 2U);
    EXPECT_TRUE(isDark(*pdf.getPage(0), 130, 200));
}

TEST_F(ExportSnapshotGtk, aStrokeDrawnOnALaterPageDuringTheExportIsNotInIt) {
    control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), 1, false);
    pump();
    askForPdf();
    PageRef second = control->getDocument()->getPage(1);
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(4);
    stroke->addPoint(Point(60, 200));
    stroke->addPoint(Point(200, 200));
    control->getDocument()->lock();
    second->getSelectedLayer()->addElement(std::move(stroke));
    control->getDocument()->unlock();

    const auto pdf = exported();
    ASSERT_EQ(pdf.getPageCount(), 2U);
    EXPECT_FALSE(isDark(*pdf.getPage(1), 130, 200));
}

/// The export is of a copy of the pages: links still find them, and hidden layers stay hidden
TEST_F(ExportSnapshotGtk, theCopyKeepsLinksToPagesAndHiddenLayers) {
    control->getPageController().insertPage(std::make_shared<XojPage>(595, 842), 1, false);
    pump();
    Stroke* link = addStroke(200);
    link->setLink(std::make_shared<PageTarget>(control->getDocument()->getPage(1)->getId()));
    auto* hidden = new Layer();
    auto stroke = std::make_unique<Stroke>();
    stroke->setWidth(4);
    stroke->addPoint(Point(60, 300));
    stroke->addPoint(Point(200, 300));
    hidden->addElement(std::move(stroke));
    hidden->setVisible(false);
    page->getLayers().push_back(hidden);  // the page owns it
    askForPdf();

    const auto pdf = exported();
    ASSERT_EQ(pdf.getPageCount(), 2U);
    EXPECT_FALSE(isDark(*pdf.getPage(0), 130, 300)) << "a hidden layer was exported";
    bool toSecondPage = false;
    for (const auto& l: pdf.getPage(0)->getLinks()) {
        const auto destination = l.action->getDestination();
        toSecondPage |= destination && destination->getPdfPage() == 1;
    }
    EXPECT_TRUE(toSecondPage) << "the link to the second page is gone";
}

TEST_F(ExportSnapshotGtk, anImageExportKeepsAStrokeSelectedDuringIt) {
    addStroke(200);
    holdWorker();
    auto parameters = std::make_unique<ExportParameters>();
    parameters->format = xoj::exporting::ExportFormatRegistry::builtin().find("png");
    ASSERT_NE(parameters->format, nullptr);
    parameters->backgroundType = EXPORT_BACKGROUND_ALL;
    parameters->pageRanges = {{0, 0}};
    parameters->qualityParameter = {EXPORT_QUALITY_DPI, 72};
    auto* job = new CustomExportJob(control.get(), dir / "out.png", std::move(parameters));
    control->getScheduler()->addJob(job, JOB_PRIORITY_NONE);
    job->unref();
    choose(TOOL_SELECT_RECT);
    view->onButtonPressEvent(pos(50, 150));
    view->onMotionNotifyEvent(pos(550, 250));
    view->onButtonReleaseEvent(pos(550, 250));
    pump();
    ASSERT_NE(xournal->getSelection(), nullptr);
    releaseWorker();

    cairo_surface_t* image = cairo_image_surface_create_from_png((dir / "out.png").string().c_str());
    ASSERT_EQ(cairo_surface_status(image), CAIRO_STATUS_SUCCESS);
    const auto* data = cairo_image_surface_get_data(image);
    const auto pixel = *reinterpret_cast<const uint32_t*>(data + 200 * cairo_image_surface_get_stride(image) + 130 * 4);
    EXPECT_LT(pixel & 0xffU, 128U) << "the selected stroke is missing";
    cairo_surface_destroy(image);
}

#ifdef XOJ_HAS_GTK_UNIX_PRINT
/// The dialog stays open, and the pages are rendered after it is closed: what is printed is what print() was asked for
TEST_F(ExportSnapshotGtk, aStrokeSelectedWhileThePrintDialogIsOpenIsPrinted) {
    addStroke(200);
    const fs::path out = dir / "print.pdf";
    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_settings_new(), xoj::util::adopt);
    gtk_print_settings_set_printer(settings.get(), "Print to File");
    gtk_print_settings_set(settings.get(), GTK_PRINT_SETTINGS_OUTPUT_FILE_FORMAT, "pdf");
    const auto uri =
            xoj::util::OwnedCString::assumeOwnership(g_filename_to_uri(out.string().c_str(), nullptr, nullptr));
    gtk_print_settings_set(settings.get(), GTK_PRINT_SETTINGS_OUTPUT_URI, uri.get());
    ASSERT_TRUE(PrintHandler::savePrintSettingsAtomically(settings.get(), Util::getConfigFile(PRINT_CONFIG_FILE)));

    control->print();
    GtkPrintUnixDialog* dialog = nullptr;
    GList* windows = gtk_window_list_toplevels();
    for (GList* l = windows; l; l = l->next) {
        if (GTK_IS_PRINT_UNIX_DIALOG(l->data)) {
            dialog = GTK_PRINT_UNIX_DIALOG(l->data);
        }
    }
    g_list_free(windows);
    ASSERT_NE(dialog, nullptr);
    ASSERT_TRUE(waitFor([&] { return gtk_print_unix_dialog_get_selected_printer(dialog) != nullptr; }))
            << "Needs GTK's printer \"Print to File\"";

    choose(TOOL_SELECT_RECT);
    view->onButtonPressEvent(pos(50, 150));
    view->onMotionNotifyEvent(pos(550, 250));
    view->onButtonReleaseEvent(pos(550, 250));
    pump();
    ASSERT_NE(xournal->getSelection(), nullptr);
    g_signal_emit_by_name(dialog, "response", GTK_RESPONSE_OK);

    XojPdfDocument pdf;
    ASSERT_TRUE(waitFor(
            [&] { return !control->hasActivePrintSession() && fs::exists(out) && pdf.load(out, "", nullptr); }));
    ASSERT_EQ(pdf.getPageCount(), 1U);
    EXPECT_TRUE(isDark(*pdf.getPage(0), 130, 200)) << "the selected stroke is missing";
}
#endif

}  // namespace
