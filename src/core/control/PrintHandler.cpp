#include "PrintHandler.h"

#include <algorithm>  // for reverse, min, max
#include <cmath>      // for M_PI_2
#include <memory>     // for __shared_ptr_access
#include <string>     // for string
#include <utility>    // for move
#include <vector>     // for vector

#include <cairo-pdf.h>    // for cairo_pdf_surface_set_size
#include <cairo-ps.h>     // for cairo_ps_surface_set_size, dsc comments
#include <cairo.h>        // for cairo_rotate, cairo_translate, cairo_t
#include <config-dev.h>   // for PRINT_CONFIG_FILE
#include <glib-object.h>  // for g_object_unref, G_CALLBACK, g_signa...
#include <glib.h>         // for GError, g_error_free, g_warning

#include "model/Document.h"       // for Document
#include "model/PageRef.h"        // for PageRef
#include "model/PageType.h"       // for PageType
#include "model/XojPage.h"        // for XojPage
#include "pdf/base/XojPdfPage.h"  // for XojPdfPageSPtr, XojPdfPage
#include "util/Assert.h"          // for xoj_assert
#include "util/PathUtil.h"        // for getConfigFile
#include "util/StringUtils.h"     // for char_cast
#include "util/XojMsgBox.h"       // for XojMsgBox
#include "util/i18n.h"            // for _
#include "util/raii/GObjectSPtr.h"  // for GObjectSPtr
#include "util/safe_casts.h"      // for strict_cast
#include "view/DocumentView.h"    // for DocumentView

#include "filesystem.h"  // for exists, remove, path

// GTK's own print dialog (GtkPrintUnixDialog) and the print job it feeds (GtkPrintJob). They are used instead of
// gtk_print_operation_run() because the latter hands the whole dialog to the org.freedesktop.portal.Print portal when
// one is running (xdg-desktop-portal-gtk is a GTK3 dialog on most desktops). With the in-process dialog the look is
// the GTK4/Libadwaita one everywhere. Platforms without GtkPrintUnixDialog keep the GtkPrintOperation code path.
#if defined(__has_include)
#if __has_include(<gtk/gtkunixprint.h>)
#define XOJ_HAS_GTK_UNIX_PRINT 1
#include <gtk/gtkunixprint.h>
#endif
#endif


#ifdef XOJ_HAS_GTK_UNIX_PRINT
namespace {
inline void handlePrintError(GError*& error, const char* message) {
    if (error) {
        g_warning(message, error->message);
        g_error_free(error);
        error = nullptr;
    }
}

/// Draws one Xournal++ page to the (already sized) cairo context of the print surface
void drawPage(cairo_t* cr, Document* doc, PageRef page, double scale) {
    if (scale != 1.0) {
        cairo_scale(cr, scale, scale);
    }

    // For better quality printing, we use a dedicated pdf-renderer in this case
    if (page->getBackgroundType().isPdfPage()) {
        XojPdfPageSPtr popplerPage = doc->getPdfPage(page->getPdfPageNr());
        if (popplerPage) {
            popplerPage->renderForPrinting(cr);
        }
    }

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;
    flags.showPDF = xoj::view::HIDE_PDF_BACKGROUND;  // Already printed (if any)

    DocumentView view;
    view.drawPage(page, cr, true /* dont render eraseable */, flags);
}

/// Every page keeps its own orientation and size: a landscape page gives a landscape page in the output.
void setSurfacePageSize(cairo_surface_t* surface, double width, double height) {
    switch (cairo_surface_get_type(surface)) {
        case CAIRO_SURFACE_TYPE_PS:
            cairo_ps_surface_set_size(surface, width, height);
            cairo_ps_surface_dsc_begin_page_setup(surface);
            cairo_ps_surface_dsc_comment(surface,
                                         width > height ? "%%PageOrientation: Landscape" :
                                                          "%%PageOrientation: Portrait");
            break;
        case CAIRO_SURFACE_TYPE_PDF:
            cairo_pdf_surface_set_size(surface, width, height);
            break;
        default:
            break;  // e.g. SVG: the size can not change from page to page
    }
}

/// 0-based indices of the pages to print, in printing order, copies included (what the job says we have to do by
/// hand; everything the printer handles itself is already reflected in the job's getters).
std::vector<size_t> collectPages(GtkPrintJob* job, size_t pageCount, size_t currentPage) {
    std::vector<size_t> pages;
    pages.reserve(pageCount);

    switch (gtk_print_job_get_pages(job)) {
        case GTK_PRINT_PAGES_CURRENT:
            if (currentPage < pageCount) {
                pages.push_back(currentPage);
            }
            break;
        case GTK_PRINT_PAGES_RANGES: {
            int nRanges = 0;
            GtkPageRange* ranges = gtk_print_job_get_page_ranges(job, &nRanges);
            for (int i = 0; i < nRanges; i++) {
                int start = std::max(ranges[i].start, 0);
                int end = std::min(ranges[i].end, strict_cast<int>(pageCount) - 1);
                for (int p = start; p <= end; p++) {
                    pages.push_back(static_cast<size_t>(p));
                }
            }
            g_free(ranges);
            break;
        }
        case GTK_PRINT_PAGES_ALL:
        case GTK_PRINT_PAGES_SELECTION:
        default:
            for (size_t p = 0; p < pageCount; p++) {
                pages.push_back(p);
            }
            break;
    }

    GtkPageSet pageSet = gtk_print_job_get_page_set(job);
    if (pageSet != GTK_PAGE_SET_ALL) {
        // Odd/even refer to the page numbers (starting at 1), i.e. index 0 is odd
        const bool keepEven = pageSet == GTK_PAGE_SET_EVEN;
        pages.erase(std::remove_if(pages.begin(), pages.end(), [&](size_t p) { return ((p + 1) % 2 == 0) != keepEven; }),
                    pages.end());
    }

    if (gtk_print_job_get_reverse(job)) {
        std::reverse(pages.begin(), pages.end());
    }

    const int copies = std::max(gtk_print_job_get_num_copies(job), 1);
    if (copies > 1) {
        std::vector<size_t> all;
        all.reserve(pages.size() * static_cast<size_t>(copies));
        if (gtk_print_job_get_collate(job)) {
            for (int c = 0; c < copies; c++) {
                all.insert(all.end(), pages.begin(), pages.end());
            }
        } else {
            for (size_t p: pages) {
                all.insert(all.end(), static_cast<size_t>(copies), p);
            }
        }
        pages = std::move(all);
    }
    return pages;
}

void showError(const std::string& msg, GtkWindow* parent) { XojMsgBox::showErrorToUser(parent, msg); }

/// The parent window may be destroyed before the (asynchronous) job is sent: only keep a weak reference to it
struct JobSentData {
    explicit JobSentData(GtkWindow* parent) { g_weak_ref_init(&parentRef, parent); }
    JobSentData(const JobSentData&) = delete;
    JobSentData& operator=(const JobSentData&) = delete;
    ~JobSentData() { g_weak_ref_clear(&parentRef); }
    GWeakRef parentRef;
};

void onJobSent(GtkPrintJob* job, gpointer userData, const GError* error) {
    std::unique_ptr<JobSentData> data(static_cast<JobSentData*>(userData));
    if (error) {
        // Null if the parent got destroyed in the meantime
        xoj::util::GObjectSPtr<GtkWindow> parent(static_cast<GtkWindow*>(g_weak_ref_get(&data->parentRef)),
                                                 xoj::util::adopt);
        showError(FS(_F("Running print operation failed with {1}") % error->message), parent.get());
    }
    g_object_unref(job);
}

struct PrintRun {
    Document* doc;
    size_t currentPage;
    GtkWindow* parent;
    fs::path settingsFile;
};

/// Pages are rendered into the job's surface a slice at a time, so the UI stays responsive (and the print can be
/// cancelled) while a big document is being printed.
constexpr gint64 FIRST_SLICE_US = 250 * 1000;  // Rendered synchronously: small prints never show a progress window
constexpr gint64 SLICE_US = 40 * 1000;         // Per main loop iteration afterwards

struct PrintJobState {
    PrintJobState(Document* doc, GtkWindow* parent, GtkPrintJob* job, cairo_surface_t* surface, GtkPrintSettings* settings,
                  fs::path settingsFile, double scale, std::vector<PageRef> pages):
            doc(doc),
            job(job),
            surface(surface),
            settings(settings),
            settingsFile(std::move(settingsFile)),
            scale(scale),
            pages(std::move(pages)) {
        g_weak_ref_init(&parentRef, parent);
    }
    PrintJobState(const PrintJobState&) = delete;
    PrintJobState& operator=(const PrintJobState&) = delete;
    ~PrintJobState() {
        if (progressWindow) {
            gtk_window_destroy(GTK_WINDOW(progressWindow));
        }
        g_object_unref(settings);
        g_weak_ref_clear(&parentRef);
    }

    /// Null if the parent got destroyed in the meantime
    xoj::util::GObjectSPtr<GtkWindow> getParent() {
        return xoj::util::GObjectSPtr<GtkWindow>(static_cast<GtkWindow*>(g_weak_ref_get(&parentRef)), xoj::util::adopt);
    }

    Document* doc;
    GtkPrintJob* job;          // Owned until it is sent (or aborted)
    cairo_surface_t* surface;  // Owned by the job
    GtkPrintSettings* settings;
    fs::path settingsFile;
    double scale;
    std::vector<PageRef> pages;  // Snapshot taken when the print started, in printing order
    size_t next = 0;
    GWeakRef parentRef;

    GtkWidget* progressWindow = nullptr;
    GtkWidget* progressBar = nullptr;
    GtkWidget* progressLabel = nullptr;
    guint idleId = 0;
};

/// Draws pages until the time budget is used up. Returns true once every page is drawn.
bool renderSlice(PrintJobState* s, gint64 budgetUs) {
    const gint64 start = g_get_monotonic_time();
    while (s->next < s->pages.size()) {
        const PageRef& page = s->pages[s->next];
        setSurfacePageSize(s->surface, page->getWidth(), page->getHeight());
        cairo_t* cr = cairo_create(s->surface);
        s->doc->lock_shared();  // Only around one page: the UI may need the document between two pages
        drawPage(cr, s->doc, page, s->scale > 0.0 ? s->scale : 1.0);
        s->doc->unlock_shared();
        cairo_show_page(cr);
        cairo_destroy(cr);
        s->next++;
        if (g_get_monotonic_time() - start >= budgetUs) {
            break;
        }
    }
    return s->next >= s->pages.size();
}

/// Throws away the job without sending anything
void abortPrint(PrintJobState* s) {
    if (s->idleId) {
        g_source_remove(s->idleId);
    }
    g_object_unref(s->job);
    delete s;
}

/// Every page is drawn: close the surface and hand the job to the printer
void finishPrint(PrintJobState* s) {
    cairo_surface_finish(s->surface);
    if (cairo_surface_status(s->surface) != CAIRO_STATUS_SUCCESS) {
        auto parent = s->getParent();
        showError(FS(_F("Running print operation failed with {1}") % cairo_status_to_string(cairo_surface_status(s->surface))),
                  parent.get());
        abortPrint(s);
        return;
    }

    gtk_print_settings_to_file(s->settings, char_cast(s->settingsFile.u8string().c_str()), nullptr);

    // The job is unreferenced in onJobSent()
    auto parent = s->getParent();
    gtk_print_job_send(s->job, onJobSent, new JobSentData(parent.get()), nullptr);
    s->job = nullptr;
    delete s;
}

void updateProgress(PrintJobState* s) {
    if (!s->progressWindow) {
        return;
    }
    const double total = static_cast<double>(s->pages.size());
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(s->progressBar), total > 0 ? static_cast<double>(s->next) / total : 1.0);
    std::string text = FS(_F("Page {1} of {2}") % std::min(s->next + 1, s->pages.size()) % s->pages.size());
    gtk_label_set_text(GTK_LABEL(s->progressLabel), text.c_str());
}

gboolean printIdle(gpointer data) {
    auto* s = static_cast<PrintJobState*>(data);
    const bool done = renderSlice(s, SLICE_US);
    if (done) {
        s->idleId = 0;
        finishPrint(s);
        return G_SOURCE_REMOVE;
    }
    updateProgress(s);
    return G_SOURCE_CONTINUE;
}

void onCancelClicked(GtkButton*, gpointer data) { abortPrint(static_cast<PrintJobState*>(data)); }

gboolean onProgressCloseRequest(GtkWindow*, gpointer data) {
    abortPrint(static_cast<PrintJobState*>(data));
    return TRUE;  // The window is destroyed with the state
}

void showProgressWindow(PrintJobState* s, GtkWindow* parent) {
    GtkWidget* win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), _("Printing"));
    gtk_window_set_modal(GTK_WINDOW(win), true);
    gtk_window_set_resizable(GTK_WINDOW(win), false);
    gtk_window_set_default_size(GTK_WINDOW(win), 360, -1);
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(win), parent);
    }

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);

    s->progressLabel = gtk_label_new("");
    gtk_widget_set_halign(s->progressLabel, GTK_ALIGN_START);
    s->progressBar = gtk_progress_bar_new();
    GtkWidget* cancel = gtk_button_new_with_mnemonic(_("_Cancel"));
    gtk_widget_set_halign(cancel, GTK_ALIGN_END);

    gtk_box_append(GTK_BOX(box), s->progressLabel);
    gtk_box_append(GTK_BOX(box), s->progressBar);
    gtk_box_append(GTK_BOX(box), cancel);
    gtk_window_set_child(GTK_WINDOW(win), box);

    g_signal_connect(cancel, "clicked", G_CALLBACK(onCancelClicked), s);
    g_signal_connect(win, "close-request", G_CALLBACK(onProgressCloseRequest), s);

    s->progressWindow = win;
    updateProgress(s);
    gtk_window_present(GTK_WINDOW(win));
}

/// Prints the pages chosen in the dialog (tells the user if nothing could be sent)
void printWithJob(PrintRun* run, GtkPrinter* printer, GtkPrintSettings* settings, GtkPageSetup* pageSetup) {
    GtkPrintJob* job = gtk_print_job_new("Xournal++", printer, settings, pageSetup);

    GError* error{};
    cairo_surface_t* surface = gtk_print_job_get_surface(job, &error);  // owned by the job
    if (!surface) {
        showError(FS(_F("Running print operation failed with {1}") % (error ? error->message : "no surface")),
                  run->parent);
        if (error) {
            g_error_free(error);
        }
        g_object_unref(job);
        return;
    }

    // Snapshot the pages: they stay valid however the document changes while we are rendering
    std::vector<PageRef> pages;
    run->doc->lock_shared();
    for (size_t pageNr: collectPages(job, run->doc->getPageCount(), run->currentPage)) {
        if (PageRef page = run->doc->getPage(pageNr)) {
            pages.push_back(std::move(page));
        }
    }
    run->doc->unlock_shared();

    if (pages.empty()) {
        showError(_("Nothing to print: the selected page range is empty."), run->parent);
        g_object_unref(job);
        return;
    }

    auto* state = new PrintJobState(run->doc, run->parent, job, surface, g_object_ref(settings), run->settingsFile,
                                    gtk_print_job_get_scale(job), std::move(pages));
    if (renderSlice(state, FIRST_SLICE_US)) {
        finishPrint(state);
        return;
    }

    // Big document: keep going from the main loop, with a progress window the user can cancel
    showProgressWindow(state, run->parent);
    state->idleId = g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, printIdle, state, nullptr);
}

void onDialogResponse(GtkDialog* dialog, int response, gpointer data) {
    auto* run = static_cast<PrintRun*>(data);
    auto* printDialog = GTK_PRINT_UNIX_DIALOG(dialog);

    if (response == GTK_RESPONSE_OK) {
        GtkPrinter* printer = gtk_print_unix_dialog_get_selected_printer(printDialog);
        GtkPrintSettings* settings = gtk_print_unix_dialog_get_settings(printDialog);  // new reference
        GtkPageSetup* pageSetup = gtk_print_unix_dialog_get_page_setup(printDialog);   // borrowed
        if (printer) {
            printWithJob(run, printer, settings, pageSetup);
        } else {
            showError(_("No printer selected."), run->parent);
        }
        g_object_unref(settings);
    }

    gtk_window_destroy(GTK_WINDOW(dialog));
    delete run;
}
}  // namespace

void PrintHandler::print(Document* doc, size_t currentPage, GtkWindow* parent) {
    GtkPrintSettings* settings{};
    auto filepath = Util::getConfigFile(PRINT_CONFIG_FILE);
    if (fs::exists(filepath)) {
        GError* error{};
        settings = gtk_print_settings_new_from_file(char_cast(filepath.u8string().c_str()), &error);
        handlePrintError(error, "Loading print settings failed with: %s");
        fs::remove(filepath);
    }
    if (settings == nullptr) {
        settings = gtk_print_settings_new();
    }

    GtkWidget* dialog = gtk_print_unix_dialog_new(_("Print"), parent);
    auto* printDialog = GTK_PRINT_UNIX_DIALOG(dialog);
    // What we can do ourselves when the printer can not. The dialog only offers a control if the printer or this
    // flag set provides it. (No GTK_PRINT_CAPABILITY_PREVIEW: there is no preview window, so there is no button.)
    gtk_print_unix_dialog_set_manual_capabilities(
            printDialog, static_cast<GtkPrintCapabilities>(GTK_PRINT_CAPABILITY_PAGE_SET | GTK_PRINT_CAPABILITY_COPIES |
                                                           GTK_PRINT_CAPABILITY_COLLATE | GTK_PRINT_CAPABILITY_REVERSE |
                                                           GTK_PRINT_CAPABILITY_SCALE));
    gtk_print_unix_dialog_set_embed_page_setup(printDialog, true);
    gtk_print_unix_dialog_set_support_selection(printDialog, false);
    gtk_print_unix_dialog_set_has_selection(printDialog, false);
    gtk_print_unix_dialog_set_current_page(printDialog, strict_cast<int>(currentPage));
    gtk_print_unix_dialog_set_settings(printDialog, settings);
    g_object_unref(settings);

    auto* run = new PrintRun{doc, currentPage, parent, std::move(filepath)};
    g_signal_connect(dialog, "response", G_CALLBACK(onDialogResponse), run);

    gtk_window_set_modal(GTK_WINDOW(dialog), true);
    gtk_window_present(GTK_WINDOW(dialog));
}

#else  // !XOJ_HAS_GTK_UNIX_PRINT
namespace {
void drawPage(GtkPrintOperation* /*operation*/, GtkPrintContext* context, int pageNr, Document* doc) {
    cairo_t* cr = gtk_print_context_get_cairo_context(context);

    PageRef page = doc->getPage(static_cast<size_t>(pageNr));
    if (!page) {
        return;
    }

    double width = page->getWidth();
    double height = page->getHeight();

    if (width > height) {
        cairo_rotate(cr, M_PI_2);
        cairo_translate(cr, 0, -height);
    }

    // For better quality printing, we use a dedicated pdf-renderer in this case
    if (page->getBackgroundType().isPdfPage()) {
        XojPdfPageSPtr popplerPage = doc->getPdfPage(page->getPdfPageNr());
        if (popplerPage) {
            popplerPage->renderForPrinting(cr);
        }
    }

    xoj::view::BackgroundFlags flags = xoj::view::BACKGROUND_SHOW_ALL;
    flags.showPDF = xoj::view::HIDE_PDF_BACKGROUND;  // Already printed (if any)

    DocumentView view;
    view.drawPage(page, cr, true /* dont render eraseable */, flags);
}

void requestPageSetup(GtkPrintOperation* /*op*/, GtkPrintContext* /*ctx*/, int pageNr, GtkPageSetup* setup,
                      Document* doc) {
    PageRef page = doc->getPage(static_cast<size_t>(pageNr));  // Can't be negative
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

inline void handlePrintError(GError*& error, const char* message) {
    if (error) {
        g_warning(message, error->message);
        g_error_free(error);
        error = nullptr;
    }
}
}  // namespace

// Todo: maybe loop over this twice,
void PrintHandler::print(Document* doc, size_t currentPage, GtkWindow* parent) {
    GtkPrintSettings* settings{};
    auto filepath = Util::getConfigFile(PRINT_CONFIG_FILE);
    if (fs::exists(filepath)) {
        GError* error{};
        settings = gtk_print_settings_new_from_file(char_cast(filepath.u8string().c_str()), &error);
        handlePrintError(error, "Loading print settings failed with: %s");
        fs::remove(filepath);
    }
    if (settings == nullptr) {
        settings = gtk_print_settings_new();
    }

    GtkPrintOperation* op = gtk_print_operation_new();
    gtk_print_operation_set_print_settings(op, settings);
    gtk_print_operation_set_n_pages(op, strict_cast<int>(doc->getPageCount()));
    gtk_print_operation_set_current_page(op, strict_cast<int>(currentPage));
    gtk_print_operation_set_job_name(op, "Xournal++");
    gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
    gtk_print_operation_set_use_full_page(op, true);
    g_signal_connect(op, "draw_page", G_CALLBACK(drawPage), doc);
    g_signal_connect(op, "request-page-setup", G_CALLBACK(requestPageSetup), doc);

    GError* error{};
    GtkPrintOperationResult res = gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent, &error);
    g_object_unref(settings);
    if (GTK_PRINT_OPERATION_RESULT_APPLY == res) {
        xoj_assert(!error);
        settings = gtk_print_operation_get_print_settings(op);
        gtk_print_settings_to_file(settings, char_cast(filepath.u8string().c_str()), nullptr);
    } else if (GTK_PRINT_OPERATION_RESULT_ERROR == res) {
        xoj_assert(error);
        std::string msg = FS(_F("Running print operation failed with {1}") % error->message);
        XojMsgBox::showErrorToUser(nullptr, msg);
        g_error_free(error);
    }

    g_object_unref(op);
}

#endif  // XOJ_HAS_GTK_UNIX_PRINT
