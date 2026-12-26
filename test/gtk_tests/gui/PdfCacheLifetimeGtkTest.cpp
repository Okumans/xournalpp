/*
 * Xournal++
 *
 * The PDF caches are replaced while render jobs may be drawing from them
 *
 * @license GNU GPLv2 or later
 */

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#include <cairo-pdf.h>
#include <glib/gstdio.h>
#include <gtest/gtest.h>
#include <gtk/gtk.h>
#include <unistd.h>

#include "control/files/DocumentOpener.h"
#include "gui/PageView.h"
#include "gui/XournalView.h"

#include "SidebarGtkFixture.h"

namespace {
using namespace xoj::sidebar_test;

class PdfCacheLifetimeGtkTest: public SidebarGtkFixture {
protected:
    void SetUp() override {
        SidebarGtkFixture::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        pdf = fs::path(g_get_tmp_dir()) / ("xoj-pdf-cache-" + std::to_string(getpid()) + ".pdf");
        cairo_surface_t* surface = cairo_pdf_surface_create(pdf.string().c_str(), 595, 842);
        cairo_t* cr = cairo_create(surface);
        cairo_show_page(cr);
        // The second page is slow to render, so that a job is still busy with it when its cache is replaced
        for (int i = 0; i < 20000; ++i) {
            cairo_move_to(cr, i % 500, i % 800);
            cairo_curve_to(cr, 500, i % 700, i % 300, 800, 595, 842);
            cairo_stroke(cr);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        control->getDocumentOpener().openFileWithoutSavingTheCurrentDocument(pdf, false, -1, [](bool) {});
        showTab(PAGES_TAB);
        runMainLoop(500);
    }

    void TearDown() override {
        SidebarGtkFixture::TearDown();
        if (!pdf.empty()) {
            g_remove(pdf.string().c_str());
        }
    }

    /// Runs `replace` while the job queued by `start` is running, held up at the document lock before it draws
    void replaceUnderAJob(const std::function<void()>& start, const std::function<void()>& replace) {
        // Queuing a job takes the document lock too: the jobs are held back until the writer has it
        control->getScheduler()->lock();
        start();
        std::atomic<bool> locked{false};
        std::thread writer([this, &locked]() {
            control->getDocument()->lock();
            locked = true;
            g_usleep(1000000);
            control->getDocument()->unlock();
        });
        while (!locked) {
            g_usleep(1000);
        }
        control->getScheduler()->unlock();
        g_usleep(150000);  // the job is now waiting for the document
        replace();
        writer.join();
        runMainLoop(300);
    }

    fs::path pdf;
};

TEST_F(PdfCacheLifetimeGtkTest, previewCacheReplacedUnderARunningJob) {
    // The canvas hears of a new document first and waits for the running jobs there, which hides who owns the previews'
    // cache. With the first page in the cache already, the job of the second one uses what the cache has allocated.
    window->getXournal()->unregisterListener();
    control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);  // new previews with an empty cache
    runMainLoop(100);                                        // their jobs are now at the slow page
    control->fireDocumentChanged(DOCUMENT_CHANGE_COMPLETE);
    runMainLoop(300);
}

/// As MissingPdfUndoAction and PageBackgroundChangeController do
TEST_F(PdfCacheLifetimeGtkTest, canvasCacheReplacedUnderARunningJob) {
    replaceUnderAJob([this]() { window->getXournal()->getViewFor(0)->rerenderPage(); },
                     [this]() { window->getXournal()->recreatePdfCache(); });
}

}  // namespace
