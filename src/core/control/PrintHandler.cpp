#include "PrintHandler.h"

#include <algorithm>     // for min
#include <atomic>        // for atomic
#include <cmath>         // for M_PI_2
#include <cstdint>       // for uint64_t
#include <iterator>      // for next
#include <memory>        // for unique_ptr, make_unique
#include <optional>      // for optional
#include <shared_mutex>  // for shared_lock
#include <string>        // for string
#include <system_error>  // for error_code
#include <thread>        // for thread
#include <utility>       // for move
#include <vector>        // for vector

#include <cairo-pdf.h>    // for cairo_pdf_surface_set_size
#include <cairo-ps.h>     // for cairo_ps_surface_set_size, dsc comments
#include <cairo.h>        // for cairo_rotate, cairo_translate, cairo_t
#include <config-dev.h>   // for PRINT_CONFIG_FILE
#include <glib-object.h>  // for g_object_unref, G_CALLBACK, g_signa...
#include <glib.h>         // for GError, g_error_free, g_warning

#include "control/GtkUnixPrint.h"         // for GtkPrintUnixDialog, GtkPrintJob, XOJ_HAS_GTK_UNIX_PRINT
#include "control/OutputSource.h"         // for OutputSource
#include "control/PrintPages.h"           // for collectPages, orientationOf, writeSelection
#include "gui/dialog/PrintOrientation.h"  // for PrintOrientation
#include "gui/dialog/PrintPagesTab.h"     // for PrintPagesTab
#include "model/Document.h"               // for Document
#include "model/PageRef.h"                // for PageRef
#include "model/PageType.h"               // for PageType
#include "model/XojPage.h"                // for XojPage
#include "pdf/base/PdfLinks.h"            // for ExportedPages, collectLinks, writeLinks
#include "pdf/base/XojPdfDocument.h"      // for XojPdfDocument
#include "pdf/base/XojPdfPage.h"          // for XojPdfPageSPtr, XojPdfPage
#include "util/Assert.h"                  // for xoj_assert
#include "util/PathUtil.h"                // for getConfigFile, ensureFolderExists, replaceFile
#include "util/StringUtils.h"             // for char_cast
#include "util/Util.h"                    // for execInUiThread, getPid
#include "util/XojMsgBox.h"               // for XojMsgBox
#include "util/i18n.h"                    // for _
#include "util/raii/AliveFlag.h"          // for AliveFlag, AliveToken
#include "util/raii/GLibGuards.h"         // for GErrorGuard
#include "util/raii/GObjectSPtr.h"        // for GObjectSPtr
#include "util/raii/GSourceURef.h"        // for GSourceURef
#include "util/raii/GtkWindowUPtr.h"      // for GtkWindowUPtr
#include "util/safe_casts.h"              // for strict_cast
#include "view/DocumentView.h"            // for DocumentView

#include "filesystem.h"  // for exists, remove, path

namespace {

inline void handlePrintError(GError*& error, const char* message) {
    if (error) {
        g_warning(message, error->message);
        g_error_free(error);
        error = nullptr;
    }
}

/// The settings of the last print, without its pages: they say nothing about the document printed next
xoj::util::GObjectSPtr<GtkPrintSettings> loadPrintSettings(const fs::path& filepath) {
    GtkPrintSettings* settings = nullptr;
    if (fs::exists(filepath)) {
        GError* error = nullptr;
        settings = gtk_print_settings_new_from_file(char_cast(filepath.u8string().c_str()), &error);
        handlePrintError(error, "Loading print settings failed with: %s");
    }
    if (settings == nullptr) {
        settings = gtk_print_settings_new();
    }
    gtk_print_settings_unset(settings, GTK_PRINT_SETTINGS_PRINT_PAGES);
    gtk_print_settings_unset(settings, GTK_PRINT_SETTINGS_PAGE_RANGES);
    return xoj::util::GObjectSPtr<GtkPrintSettings>(settings, xoj::util::adopt);
}

/// Overrides the pages in the settings, if pages of the document have been selected
void applySelectedPages(GtkPrintSettings* settings, const std::vector<size_t>& selectedPages, size_t pageCount) {
    std::vector<bool> selection(pageCount, false);
    bool any = false;
    for (size_t p: selectedPages) {
        if (p < pageCount) {
            selection[p] = true;
            any = true;
        }
    }
    if (any) {
        xoj::printing::writeSelection(settings, selection);
    }
}

/// For every page
std::vector<bool> getLandscapePages(Document& doc) {
    std::shared_lock<Document> lock(doc);
    std::vector<bool> res(doc.getPageCount());
    for (size_t p = 0; p < res.size(); ++p) {
        const PageRef page = doc.getPage(p);
        res[p] = page->getWidth() > page->getHeight();
    }
    return res;
}

void showError(const std::string& msg, GtkWindow* parent) { XojMsgBox::showErrorToUser(parent, msg); }

/// Draws one Xournal++ page to the (already sized) cairo context of the print surface
void drawPage(cairo_t* cr, const XojPdfDocument& pdfDoc, DocumentView& view, const PageRef& page, double scale,
              const xoj::pdf::ExportedPages& printedPages) {
    if (scale != 1.0) {
        cairo_scale(cr, scale, scale);
    }

    // For better quality printing, we use a dedicated pdf-renderer in this case
    XojPdfPageSPtr popplerPage;
    if (page->getBackgroundType().isPdfPage()) {
        popplerPage = pdfDoc.getPage(page->getPdfPageNr());
        if (popplerPage) {
            popplerPage->renderForPrinting(cr);
        }
    }

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;
    flags.showPDF = xoj::view::HIDE_PDF_BACKGROUND;  // Already printed (if any)

    view.drawPage(page, cr, true /* dont render eraseable */, flags);

    // For a print to a PDF file
    xoj::pdf::writeLinks(cr, xoj::pdf::collectLinks(xoj::pdf::visibleLayersOf(*page), printedPages, popplerPage.get()));
}

class InactivePrintSession final: public PrintHandler::PrintSession {
public:
    void cancel() override {}
    [[nodiscard]] bool isActive() const override { return false; }
};

}  // namespace

bool PrintHandler::savePrintSettingsAtomically(GtkPrintSettings* settings, const fs::path& targetPath) {
    if (!settings || targetPath.empty()) {
        return false;
    }

    Util::ensureFolderExists(targetPath.parent_path());

    static std::atomic<uint64_t> tmpSeq{0};
    fs::path tmpPath = targetPath;
    tmpPath += ".tmp." + std::to_string(Util::getPid()) + "." + std::to_string(++tmpSeq);

    xoj::util::GErrorGuard error{};
    if (!gtk_print_settings_to_file(settings, char_cast(tmpPath.u8string().c_str()), xoj::util::out_ptr(error))) {
        g_warning("Saving print settings to temporary file failed: %s", error ? error->message : "unknown error");
        std::error_code ec;
        fs::remove(tmpPath, ec);
        return false;
    }

    // Keeps a symbolic link and syncs; removes tmpPath upon failure
    if (const auto failure = Util::replaceFile(tmpPath, targetPath, {}); !failure.empty()) {
        g_warning("Saving print settings failed: %s", failure.c_str());
        return false;
    }

    return true;
}

#ifdef XOJ_HAS_GTK_UNIX_PRINT
namespace {

/// Every page keeps its own orientation and size: a landscape page gives a landscape page in the output.
void setSurfacePageSize(cairo_surface_t* surface, double width, double height) {
    switch (cairo_surface_get_type(surface)) {
        case CAIRO_SURFACE_TYPE_PS:
            cairo_ps_surface_set_size(surface, width, height);
            cairo_ps_surface_dsc_begin_page_setup(surface);
            cairo_ps_surface_dsc_comment(
                    surface, width > height ? "%%PageOrientation: Landscape" : "%%PageOrientation: Portrait");
            break;
        case CAIRO_SURFACE_TYPE_PDF:
            cairo_pdf_surface_set_size(surface, width, height);
            break;
        default:
            break;  // e.g. SVG: the size can not change from page to page
    }
}

/// The pages to print, in printing order (what the job says we have to do by hand; everything the printer handles
/// itself is already reflected in the job's getters).
std::vector<size_t> collectPagesOfJob(GtkPrintJob* job, size_t pageCount, size_t currentPage) {
    xoj::printing::PrintRange range{gtk_print_job_get_pages(job)};
    int nRanges = 0;
    const GtkPageRange* ranges = gtk_print_job_get_page_ranges(job, &nRanges);  // owned by the job
    range.ranges.assign(ranges, std::next(ranges, nRanges));

    const xoj::printing::PageHandling handling{
            gtk_print_job_get_page_set(job), static_cast<bool>(gtk_print_job_get_reverse(job)),
            gtk_print_job_get_num_copies(job), static_cast<bool>(gtk_print_job_get_collate(job))};
    return xoj::printing::collectPages(range, handling, pageCount, currentPage);
}

/// The parent window may be destroyed before the (asynchronous) job is sent: only keep a weak reference to it.
struct JobSentData {
    JobSentData(GtkWindow* parent, xoj::util::GObjectSPtr<GtkPrintJob> job): job(std::move(job)) {
        g_weak_ref_init(&parentRef, parent);
    }
    JobSentData(const JobSentData&) = delete;
    JobSentData& operator=(const JobSentData&) = delete;
    ~JobSentData() { g_weak_ref_clear(&parentRef); }
    GWeakRef parentRef{};
    xoj::util::GObjectSPtr<GtkPrintJob> job;
};

void onJobSent(GtkPrintJob* /*job*/, gpointer userData, const GError* error) {
    std::unique_ptr<JobSentData> data(static_cast<JobSentData*>(userData));
    if (error) {
        // Null if the parent got destroyed in the meantime
        xoj::util::GObjectSPtr<GtkWindow> parent(static_cast<GtkWindow*>(g_weak_ref_get(&data->parentRef)),
                                                 xoj::util::adopt);
        showError(FS(_F("Running print operation failed with {1}") % error->message), parent.get());
    }
}

constexpr guint PROGRESS_WINDOW_DELAY_MS = 150;

class UnixPrintSession final: public PrintHandler::PrintSession {
public:
    UnixPrintSession(OutputSource output, GladeSearchpath* gladeSearchPath, Settings* settings, size_t currentPage,
                     const std::vector<size_t>& selectedPages, GtkWindow* parent, fs::path settingsFile,
                     std::function<void()> onFinished):
            source(std::move(output)),
            doc(this->source->document()),
            currentPage(currentPage),
            settingsFile(std::move(settingsFile)),
            onFinished(std::move(onFinished)) {
        g_weak_ref_init(&parentRef, parent);

        auto initialSettings = loadPrintSettings(this->settingsFile);
        auto landscapePages = getLandscapePages(*doc);
        const size_t pageCount = landscapePages.size();
        applySelectedPages(initialSettings.get(), selectedPages, pageCount);

        GtkWidget* dialog = gtk_print_unix_dialog_new(_("Print"), parent);
        auto* printDialog = GTK_PRINT_UNIX_DIALOG(dialog);
        // What we can do ourselves when the printer can not. The dialog only offers a control if the printer or this
        // flag set provides it. (No GTK_PRINT_CAPABILITY_PREVIEW: there is no preview window, so there is no button.)
        gtk_print_unix_dialog_set_manual_capabilities(
                printDialog,
                static_cast<GtkPrintCapabilities>(GTK_PRINT_CAPABILITY_PAGE_SET | GTK_PRINT_CAPABILITY_COPIES |
                                                  GTK_PRINT_CAPABILITY_COLLATE | GTK_PRINT_CAPABILITY_REVERSE |
                                                  GTK_PRINT_CAPABILITY_SCALE));
        gtk_print_unix_dialog_set_embed_page_setup(printDialog, true);
        gtk_print_unix_dialog_set_support_selection(printDialog, false);
        gtk_print_unix_dialog_set_has_selection(printDialog, false);
        gtk_print_unix_dialog_set_current_page(printDialog, strict_cast<int>(currentPage));
        orientation = std::make_unique<xoj::popup::PrintOrientation>(printDialog, initialSettings.get(),
                                                                     std::move(landscapePages), currentPage);
        gtk_print_unix_dialog_set_settings(printDialog, initialSettings.get());
        if (pageCount > 1) {
            pagesTab = std::make_unique<xoj::popup::PrintPagesTab>(printDialog, initialSettings.get(), gladeSearchPath,
                                                                   doc, settings, pageCount, currentPage);
        }

        gtk_window_set_modal(GTK_WINDOW(dialog), true);
        if (parent) {
            gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), true);
        }

        dialogWindow.reset(GTK_WINDOW(dialog));
        dialogResponseHandlerId =
                g_signal_connect(dialog, "response", G_CALLBACK(+[](GtkDialog*, int response, gpointer data) {
                                     static_cast<UnixPrintSession*>(data)->onDialogResponse(response);
                                 }),
                                 this);
        dialogDestroyHandlerId = g_signal_connect(dialog, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer data) {
                                                      auto* self = static_cast<UnixPrintSession*>(data);
                                                      self->dialogResponseHandlerId = 0;
                                                      self->dialogDestroyHandlerId = 0;
                                                      self->pagesTab.reset();
                                                      self->orientation.reset();
                                                      if (!self->cancelling && !self->workerThread.joinable()) {
                                                          self->active = false;
                                                          self->releaseSource();
                                                      }
                                                  }),
                                                  this);

        gtk_window_present(dialogWindow.get());
    }

    ~UnixPrintSession() override {
        cancel();
        g_weak_ref_clear(&parentRef);
    }

    UnixPrintSession(const UnixPrintSession&) = delete;
    UnixPrintSession& operator=(const UnixPrintSession&) = delete;

    void cancel() override {
        if (cancelling) {
            return;
        }
        cancelling = true;
        cancelRequested.store(true, std::memory_order_release);
        aliveFlag.invalidate();

        progressShowDelayId.cancel();
        closeDialog();

        disconnectProgressSignals();
        progressWindow.reset();

        if (workerThread.joinable()) {
            workerThread.join();
        }

        job.reset();
        surface = nullptr;
        printSettings.reset();
        pages.clear();
        active = false;
        cancelling = false;

        notifyFinished();
    }

    [[nodiscard]] bool isActive() const override { return active; }

private:
    xoj::util::GObjectSPtr<GtkWindow> getParent() {
        return xoj::util::GObjectSPtr<GtkWindow>(static_cast<GtkWindow*>(g_weak_ref_get(&parentRef)), xoj::util::adopt);
    }

    void closeDialog() {
        disconnectDialogSignals();
        pagesTab.reset();  // Stops rendering the thumbnails
        dialogWindow.reset();
    }

    void disconnectDialogSignals() {
        if (dialogWindow) {
            if (dialogResponseHandlerId != 0) {
                g_signal_handler_disconnect(dialogWindow.get(), dialogResponseHandlerId);
                dialogResponseHandlerId = 0;
            }
            if (dialogDestroyHandlerId != 0) {
                g_signal_handler_disconnect(dialogWindow.get(), dialogDestroyHandlerId);
                dialogDestroyHandlerId = 0;
            }
        } else {
            dialogResponseHandlerId = 0;
            dialogDestroyHandlerId = 0;
        }
    }

    void disconnectProgressSignals() {
        if (progressCancelButton && progressCancelHandlerId != 0) {
            g_signal_handler_disconnect(progressCancelButton, progressCancelHandlerId);
        }
        progressCancelHandlerId = 0;
        progressCancelButton = nullptr;

        if (progressWindow) {
            if (progressCloseHandlerId != 0) {
                g_signal_handler_disconnect(progressWindow.get(), progressCloseHandlerId);
            }
            if (progressDestroyHandlerId != 0) {
                g_signal_handler_disconnect(progressWindow.get(), progressDestroyHandlerId);
            }
        }
        progressCloseHandlerId = 0;
        progressDestroyHandlerId = 0;
        progressBar = nullptr;
        progressLabel = nullptr;
    }

    /// The copy of the document is as large as the document: it goes as soon as nothing reads it
    void releaseSource() {
        doc = nullptr;
        source.reset();
    }

    void notifyFinished() {
        releaseSource();
        if (onFinished) {
            auto cb = std::move(onFinished);
            cb();
        }
    }

    void onDialogResponse(int response) {
        auto* printDialog = GTK_PRINT_UNIX_DIALOG(dialogWindow.get());
        auto parent = getParent();

        if (response != GTK_RESPONSE_OK || !printDialog) {
            closeDialog();
            active = false;
            notifyFinished();
            return;
        }

        orientation->update();
        GtkPrinter* printer = gtk_print_unix_dialog_get_selected_printer(printDialog);
        xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_unix_dialog_get_settings(printDialog),
                                                          xoj::util::adopt);
        GtkPageSetup* pageSetup = gtk_print_unix_dialog_get_page_setup(printDialog);  // borrowed

        closeDialog();

        if (!printer) {
            showError(_("No printer selected."), parent.get());
            active = false;
            notifyFinished();
            return;
        }

        job.reset(gtk_print_job_new("Xournal++", printer, settings.get(), pageSetup), xoj::util::adopt);
        xoj::util::GErrorGuard error{};
        surface = gtk_print_job_get_surface(job.get(), xoj::util::out_ptr(error));  // owned by the job
        if (!surface) {
            showError(FS(_F("Running print operation failed with {1}") % (error ? error->message : "no surface")),
                      parent.get());
            job.reset();
            active = false;
            notifyFinished();
            return;
        }

        {
            std::shared_lock<Document> lock(*doc);
            pdfDoc = doc->getPdfDocument();
            pages.clear();
            for (size_t pageNr: collectPagesOfJob(job.get(), doc->getPageCount(), currentPage)) {
                if (PageRef page = doc->getPage(pageNr)) {
                    pages.push_back(std::move(page));
                }
            }
        }

        if (pages.empty()) {
            showError(_("Nothing to print: the selected page range is empty."), parent.get());
            job.reset();
            surface = nullptr;
            active = false;
            notifyFinished();
            return;
        }

        printSettings = std::move(settings);
        scale = gtk_print_job_get_scale(job.get());
        renderedCount = 0;

        progressShowDelayId = g_timeout_add(
                PROGRESS_WINDOW_DELAY_MS,
                +[](gpointer data) -> gboolean {
                    auto* self = static_cast<UnixPrintSession*>(data);
                    self->progressShowDelayId.consume();
                    if (self->active && !self->cancelling && !self->cancelRequested.load(std::memory_order_acquire)) {
                        self->showProgressWindow();
                    }
                    return G_SOURCE_REMOVE;
                },
                this);

        workerThread = std::thread([this, alive = aliveFlag.token()]() { renderWorker(alive); });
    }

    void renderWorker(xoj::util::AliveToken alive) {
        DocumentView docView;
        xoj::pdf::ExportedPages printedPages;
        for (const auto& page: pages) {
            printedPages.add(*page);
        }

        for (size_t i = 0; i < pages.size(); ++i) {
            if (cancelRequested.load(std::memory_order_acquire) || !alive) {
                return;
            }

            const PageRef& page = pages[i];
            {
                std::shared_lock<Document> docLock(*doc);
                if (cancelRequested.load(std::memory_order_acquire) || !alive) {
                    return;
                }
                setSurfacePageSize(surface, page->getWidth(), page->getHeight());
                cairo_t* cr = cairo_create(surface);
                drawPage(cr, pdfDoc, docView, page, scale > 0.0 ? scale : 1.0, printedPages);
                cairo_show_page(cr);
                cairo_destroy(cr);
            }

            if (cancelRequested.load(std::memory_order_acquire) || !alive) {
                return;
            }

            const size_t completed = i + 1;
            Util::execInUiThread([this, alive, completed]() {
                if (!alive || cancelRequested.load(std::memory_order_acquire)) {
                    return;
                }
                this->renderedCount = completed;
                updateProgress(completed);
            });
        }

        if (cancelRequested.load(std::memory_order_acquire) || !alive) {
            return;
        }

        cairo_surface_finish(surface);
        const cairo_status_t status = cairo_surface_status(surface);

        Util::execInUiThread([this, alive, status]() {
            if (!alive || cancelRequested.load(std::memory_order_acquire)) {
                return;
            }
            onRenderComplete(status);
        });
    }

    void showProgressWindow() {
        if (progressWindow) {
            return;
        }
        auto parent = getParent();

        GtkWidget* win = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(win), _("Printing"));
        gtk_window_set_modal(GTK_WINDOW(win), true);
        gtk_window_set_resizable(GTK_WINDOW(win), false);
        gtk_window_set_default_size(GTK_WINDOW(win), 360, -1);
        if (parent) {
            gtk_window_set_transient_for(GTK_WINDOW(win), parent.get());
            gtk_window_set_destroy_with_parent(GTK_WINDOW(win), true);
        }

        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
        gtk_widget_set_margin_top(box, 18);
        gtk_widget_set_margin_bottom(box, 18);
        gtk_widget_set_margin_start(box, 18);
        gtk_widget_set_margin_end(box, 18);

        progressLabel = gtk_label_new("");
        gtk_widget_set_halign(progressLabel, GTK_ALIGN_START);
        progressBar = gtk_progress_bar_new();
        GtkWidget* cancelBtn = gtk_button_new_with_mnemonic(_("_Cancel"));
        gtk_widget_set_halign(cancelBtn, GTK_ALIGN_END);
        progressCancelButton = cancelBtn;

        gtk_box_append(GTK_BOX(box), progressLabel);
        gtk_box_append(GTK_BOX(box), progressBar);
        gtk_box_append(GTK_BOX(box), cancelBtn);
        gtk_window_set_child(GTK_WINDOW(win), box);

        progressWindow.reset(GTK_WINDOW(win));

        progressCancelHandlerId = g_signal_connect(
                cancelBtn, "clicked",
                G_CALLBACK(+[](GtkButton*, gpointer data) { static_cast<UnixPrintSession*>(data)->cancel(); }), this);
        progressCloseHandlerId =
                g_signal_connect(win, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer data) -> gboolean {
                                     static_cast<UnixPrintSession*>(data)->cancel();
                                     return TRUE;
                                 }),
                                 this);
        progressDestroyHandlerId = g_signal_connect(win, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer data) {
                                                        auto* self = static_cast<UnixPrintSession*>(data);
                                                        self->progressCancelHandlerId = 0;
                                                        self->progressCancelButton = nullptr;
                                                        self->progressCloseHandlerId = 0;
                                                        self->progressDestroyHandlerId = 0;
                                                        self->progressBar = nullptr;
                                                        self->progressLabel = nullptr;
                                                        if (!self->cancelling && self->active) {
                                                            self->cancel();
                                                        }
                                                    }),
                                                    this);

        updateProgress(renderedCount);
        gtk_window_present(progressWindow.get());
    }

    void updateProgress(size_t completed) {
        if (!progressWindow || !progressBar || !progressLabel) {
            return;
        }
        const double total = static_cast<double>(pages.size());
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progressBar),
                                      total > 0 ? static_cast<double>(completed) / total : 1.0);
        std::string text = FS(_F("Page {1} of {2}") % std::min(completed + 1, pages.size()) % pages.size());
        gtk_label_set_text(GTK_LABEL(progressLabel), text.c_str());
    }

    void onRenderComplete(cairo_status_t status) {
        progressShowDelayId.cancel();
        disconnectProgressSignals();
        progressWindow.reset();

        if (workerThread.joinable()) {
            workerThread.join();
        }

        auto parent = getParent();
        if (status != CAIRO_STATUS_SUCCESS) {
            showError(FS(_F("Running print operation failed with {1}") % cairo_status_to_string(status)), parent.get());
            job.reset();
            surface = nullptr;
            printSettings.reset();
            pages.clear();
            active = false;
            notifyFinished();
            return;
        }

        PrintHandler::savePrintSettingsAtomically(printSettings.get(), settingsFile);

        GtkPrintJob* rawJob = job.get();
        auto* sentData = new JobSentData(parent.get(), std::move(job));
        gtk_print_job_send(rawJob, onJobSent, sentData, nullptr);
        surface = nullptr;
        printSettings.reset();
        pages.clear();
        active = false;
        notifyFinished();
    }

private:
    /// First: destroyed after all that reads it
    std::optional<OutputSource> source;
    Document* doc = nullptr;
    size_t currentPage = 0;
    GWeakRef parentRef{};
    fs::path settingsFile;
    std::function<void()> onFinished;

    xoj::util::GtkWindowUPtr dialogWindow;
    gulong dialogResponseHandlerId = 0;
    gulong dialogDestroyHandlerId = 0;
    std::unique_ptr<xoj::popup::PrintOrientation> orientation;  ///< In dialogWindow
    std::unique_ptr<xoj::popup::PrintPagesTab> pagesTab;  ///< In dialogWindow, null for a single page

    xoj::util::GtkWindowUPtr progressWindow;
    GtkWidget* progressBar = nullptr;
    GtkWidget* progressLabel = nullptr;
    GtkWidget* progressCancelButton = nullptr;
    gulong progressCancelHandlerId = 0;
    gulong progressCloseHandlerId = 0;
    gulong progressDestroyHandlerId = 0;
    xoj::util::GSourceURef progressShowDelayId;

    xoj::util::GObjectSPtr<GtkPrintJob> job;
    cairo_surface_t* surface = nullptr;
    xoj::util::GObjectSPtr<GtkPrintSettings> printSettings;
    double scale = 1.0;
    XojPdfDocument pdfDoc;
    std::vector<PageRef> pages;
    size_t renderedCount = 0;

    std::thread workerThread;
    std::atomic<bool> cancelRequested{false};
    xoj::util::AliveFlag aliveFlag;
    bool cancelling = false;
    bool active = true;
};

}  // namespace

std::unique_ptr<PrintHandler::PrintSession> PrintHandler::print(OutputSource source,
                                                                GladeSearchpath* gladeSearchPath, Settings* settings,
                                                                size_t currentPage,
                                                                const std::vector<size_t>& selectedPages,
                                                                GtkWindow* parent, std::function<void()> onFinished) {
    return std::make_unique<UnixPrintSession>(std::move(source), gladeSearchPath, settings, currentPage, selectedPages,
                                              parent,
                                              Util::getConfigFile(PRINT_CONFIG_FILE), std::move(onFinished));
}

#else  // !XOJ_HAS_GTK_UNIX_PRINT
namespace {

struct FallbackPrintContext {
    Document* doc = nullptr;
    XojPdfDocument pdfDoc;
    DocumentView view;
};

void drawPageFallback(GtkPrintOperation* /*operation*/, GtkPrintContext* context, int pageNr, gpointer userData) {
    auto* ctx = static_cast<FallbackPrintContext*>(userData);
    cairo_t* cr = gtk_print_context_get_cairo_context(context);

    std::shared_lock<Document> lock(*ctx->doc);
    PageRef page = ctx->doc->getPage(static_cast<size_t>(pageNr));
    if (!page) {
        return;
    }

    double width = page->getWidth();
    double height = page->getHeight();

    if (width > height) {
        cairo_rotate(cr, M_PI_2);
        cairo_translate(cr, 0, -height);
    }

    drawPage(cr, ctx->pdfDoc, ctx->view, page, 1.0, {});
}

void requestPageSetup(GtkPrintOperation* /*op*/, GtkPrintContext* /*ctx*/, int pageNr, GtkPageSetup* setup,
                      gpointer userData) {
    auto* ctx = static_cast<FallbackPrintContext*>(userData);
    std::shared_lock<Document> lock(*ctx->doc);
    PageRef page = ctx->doc->getPage(static_cast<size_t>(pageNr));  // Can't be negative
    if (!page) {
        return;
    }

    double width = page->getWidth();
    double height = page->getHeight();

    if (width > height) {
        gtk_page_setup_set_orientation(setup, GTK_PAGE_ORIENTATION_LANDSCAPE);
    } else {
        gtk_page_setup_set_orientation(setup, GTK_PAGE_ORIENTATION_PORTRAIT);
    }

    GtkPaperSize* size = gtk_paper_size_new_custom("xoj-internal", "xoj-internal", width, height, GTK_UNIT_POINTS);
    gtk_page_setup_set_paper_size(setup, size);
    gtk_paper_size_free(size);
}

}  // namespace

std::unique_ptr<PrintHandler::PrintSession> PrintHandler::print(OutputSource source,
                                                                GladeSearchpath* /*gladeSearchPath*/,
                                                                Settings* /*settings*/, size_t currentPage,
                                                                const std::vector<size_t>& selectedPages,
                                                                GtkWindow* parent, std::function<void()> onFinished) {
    Document* doc = source.document();

    auto filepath = Util::getConfigFile(PRINT_CONFIG_FILE);
    auto printSettings = loadPrintSettings(filepath);

    size_t pageCount = 0;
    XojPdfDocument pdfDoc;
    {
        std::shared_lock<Document> lock(*doc);
        pageCount = doc->getPageCount();
        pdfDoc = doc->getPdfDocument();
    }

    // The dialog shows them as a page range. It has no tab with thumbnails: GTK 4 cannot embed a custom widget in the
    // print dialog of Windows (see pageDlgProc() in gtkprintoperation-win32.c).
    applySelectedPages(printSettings.get(), selectedPages, pageCount);

    // What the dialog shows instead of the orientation of the last print. The job asks for that of every page.
    gtk_print_settings_set_orientation(
            printSettings.get(),
            xoj::printing::orientationOf(xoj::printing::collectRange(xoj::printing::readPrintRange(printSettings.get()),
                                                                     pageCount, currentPage),
                                         getLandscapePages(*doc)));

    FallbackPrintContext ctx{doc, std::move(pdfDoc), {}};

    xoj::util::GObjectSPtr<GtkPrintOperation> op(gtk_print_operation_new(), xoj::util::adopt);
    gtk_print_operation_set_print_settings(op.get(), printSettings.get());
    gtk_print_operation_set_n_pages(op.get(), strict_cast<int>(pageCount));
    gtk_print_operation_set_current_page(op.get(), strict_cast<int>(currentPage));
    gtk_print_operation_set_job_name(op.get(), "Xournal++");
    gtk_print_operation_set_unit(op.get(), GTK_UNIT_POINTS);
    gtk_print_operation_set_use_full_page(op.get(), true);
    g_signal_connect(op.get(), "draw_page", G_CALLBACK(drawPageFallback), &ctx);
    g_signal_connect(op.get(), "request-page-setup", G_CALLBACK(requestPageSetup), &ctx);

    xoj::util::GErrorGuard error{};
    GtkPrintOperationResult res = gtk_print_operation_run(op.get(), GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent,
                                                          xoj::util::out_ptr(error));
    if (GTK_PRINT_OPERATION_RESULT_APPLY == res) {
        xoj_assert(!error);
        savePrintSettingsAtomically(gtk_print_operation_get_print_settings(op.get()), filepath);
    } else if (GTK_PRINT_OPERATION_RESULT_ERROR == res) {
        xoj_assert(error);
        std::string msg = FS(_F("Running print operation failed with {1}") % error->message);
        XojMsgBox::showErrorToUser(parent, msg);
    }

    if (onFinished) {
        onFinished();
    }
    return std::make_unique<InactivePrintSession>();
}

#endif  // XOJ_HAS_GTK_UNIX_PRINT
