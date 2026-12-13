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

/// Prints the pages chosen in the dialog. Returns false (after telling the user) if nothing was sent.
bool printWithJob(PrintRun* run, GtkPrinter* printer, GtkPrintSettings* settings, GtkPageSetup* pageSetup) {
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
        return false;
    }

    run->doc->lock_shared();
    const std::vector<size_t> pages = collectPages(job, run->doc->getPageCount(), run->currentPage);
    const double scale = gtk_print_job_get_scale(job);

    bool drewAny = false;
    for (size_t pageNr: pages) {
        PageRef page = run->doc->getPage(pageNr);
        if (!page) {
            continue;
        }
        setSurfacePageSize(surface, page->getWidth(), page->getHeight());
        cairo_t* cr = cairo_create(surface);
        drawPage(cr, run->doc, page, scale > 0.0 ? scale : 1.0);
        cairo_show_page(cr);
        cairo_destroy(cr);
        drewAny = true;
    }
    run->doc->unlock_shared();

    if (!drewAny) {
        showError(_("Nothing to print: the selected page range is empty."), run->parent);
        g_object_unref(job);
        return false;
    }

    cairo_surface_finish(surface);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        showError(FS(_F("Running print operation failed with {1}") % cairo_status_to_string(cairo_surface_status(surface))),
                  run->parent);
        g_object_unref(job);
        return false;
    }

    // The job is unreferenced in onJobSent()
    gtk_print_job_send(job, onJobSent, new JobSentData(run->parent), nullptr);
    return true;
}

void onDialogResponse(GtkDialog* dialog, int response, gpointer data) {
    auto* run = static_cast<PrintRun*>(data);
    auto* printDialog = GTK_PRINT_UNIX_DIALOG(dialog);

    if (response == GTK_RESPONSE_OK) {
        GtkPrinter* printer = gtk_print_unix_dialog_get_selected_printer(printDialog);
        GtkPrintSettings* settings = gtk_print_unix_dialog_get_settings(printDialog);  // new reference
        GtkPageSetup* pageSetup = gtk_print_unix_dialog_get_page_setup(printDialog);   // borrowed
        if (printer) {
            if (printWithJob(run, printer, settings, pageSetup)) {
                gtk_print_settings_to_file(settings, char_cast(run->settingsFile.u8string().c_str()), nullptr);
            }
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
