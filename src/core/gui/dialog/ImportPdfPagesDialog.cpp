#include "ImportPdfPagesDialog.h"

#include <utility>  // for move

#include <adwaita.h>  // for adw_window_title_set_subtitle, adw_status_page_set_description

#include "pdf/base/XojPdfDocument.h"   // for XojPdfDocument
#include "pdf/base/XojPdfPage.h"       // for XojPdfPage
#include "util/ElementRange.h"         // for ElementRange
#include "util/PathUtil.h"             // for toDisplayName
#include "util/PlaceholderString.h"    // for PlaceholderString
#include "util/i18n.h"                 // for _, _F, FS, FC
#include "util/raii/CStringWrapper.h"  // for OwnedCString

constexpr auto UI_FILE = "importPdfPages.ui";
constexpr auto UI_DIALOG_NAME = "importPdfPagesDialog";
constexpr xoj::popup::PageThumbnailGrid::Size MAX_THUMBNAIL = {124, 156};

namespace xoj::popup {

ImportPdfPagesDialog::ImportPdfPagesDialog(GladeSearchpath* gladeSearchPath, fs::path pdfPath,
                                           std::function<void(const ImportPdfPagesSelection&)> callback):
        pdfPath(std::move(pdfPath)),
        callback(std::move(callback)),
        builder(gladeSearchPath, UI_FILE),
        window(GTK_WINDOW(builder.get(UI_DIALOG_NAME))) {
    for (const char* name: {UI_DIALOG_NAME, "entryRange", "btInsert", "flowBox"}) {
        gtk_widget_set_name(builder.get(name), name);
    }

    XojPdfDocument pdf;
    std::vector<PageThumbnailGrid::Size> sizes;
    GError* error = nullptr;
    if (pdf.load(this->pdfPath, "", &error)) {
        sizes.reserve(pdf.getPageCount());
        for (size_t i = 0; i < pdf.getPageCount(); ++i) {
            const auto page = pdf.getPage(i);
            sizes.push_back({page->getWidth(), page->getHeight()});
        }
        const std::string subtitle =
                FS(_F("{1} · {2} pages") % Util::toDisplayName(this->pdfPath.filename()) % sizes.size());
        adw_window_title_set_subtitle(ADW_WINDOW_TITLE(builder.get("windowTitle")), subtitle.c_str());
    } else {
        const auto reason =
                xoj::util::OwnedCString::assumeOwnership(g_markup_escape_text(error ? error->message : "", -1));
        adw_status_page_set_description(ADW_STATUS_PAGE(builder.get("loadErrorPage")), reason.get());
        gtk_stack_set_visible_child_name(GTK_STACK(builder.get("stack")), "error");
        g_clear_error(&error);
    }

    auto rendererFactory = [path = this->pdfPath]() -> PageThumbnailGrid::Renderer {
        // Its own document: poppler documents render one page at a time
        auto pdf = std::make_shared<XojPdfDocument>();
        if (!pdf->load(path, "", nullptr)) {
            return nullptr;
        }
        return [pdf](size_t n, cairo_t* cr, xoj::util::LeavableThread::Owner& owner) {
            // If the grid is gone, its state ends the thread
            (void)owner.workWithout([&] {
                if (const auto page = pdf->getPage(n)) {
                    page->render(cr);
                }
            });
        };
    };
    this->grid = std::make_unique<PageThumbnailGrid>(GTK_FLOW_BOX(builder.get("flowBox")), sizes, MAX_THUMBNAIL,
                                                     std::move(rendererFactory), [this] { updateEntry(); });
    updateEntry();

    g_signal_connect_swapped(builder.get("btSelectAll"), "clicked",
                             G_CALLBACK(+[](PageThumbnailGrid* grid) { grid->selectAll(); }), this->grid.get());
    g_signal_connect_swapped(builder.get("btSelectNone"), "clicked",
                             G_CALLBACK(+[](PageThumbnailGrid* grid) { grid->selectNone(); }), this->grid.get());
    g_signal_connect_swapped(builder.get("btSelectInvert"), "clicked",
                             G_CALLBACK(+[](PageThumbnailGrid* grid) { grid->invertSelection(); }), this->grid.get());
    g_signal_connect_swapped(builder.get("entryRange"), "changed", G_CALLBACK(+[](ImportPdfPagesDialog* self) {
                                 if (!self->updatingEntry) {
                                     self->readEntry();
                                 }
                             }),
                             this);

    // In the grid only: in the entry, Ctrl+A selects the text
    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(
            keys, "key-pressed",
            G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state, gpointer grid) -> gboolean {
                if ((state & gtk_accelerator_get_default_mod_mask()) == GDK_CONTROL_MASK && key == GDK_KEY_a) {
                    static_cast<PageThumbnailGrid*>(grid)->selectAll();
                    return true;
                }
                return false;
            }),
            this->grid.get());
    gtk_widget_add_controller(builder.get("flowBox"), keys);

    g_signal_connect_swapped(builder.get("btInsert"), "clicked",
                             G_CALLBACK(+[](ImportPdfPagesDialog* self) { self->confirm(); }), this);

    // After the dialog gave the focus to its first widget
    g_signal_connect_after(window.get(), "map",
                           G_CALLBACK(+[](GtkWidget*, gpointer entry) { gtk_widget_grab_focus(GTK_WIDGET(entry)); }),
                           builder.get("entryRange"));
}

void ImportPdfPagesDialog::updateEntry() {
    this->updatingEntry = true;
    gtk_editable_set_text(GTK_EDITABLE(builder.get("entryRange")),
                          ElementRange::format(this->grid->getSelection()).c_str());
    this->updatingEntry = false;
    updateStatus({});
}

void ImportPdfPagesDialog::readEntry() {
    const std::string text = gtk_editable_get_text(GTK_EDITABLE(builder.get("entryRange")));
    auto selection = ElementRange::parseSelection(text, this->grid->getSelection().size());
    if (!selection) {
        updateStatus(_("Enter page numbers or ranges, such as 1-3 or 1,3,5-7"));
        return;
    }
    this->grid->setSelection(std::move(*selection));
    updateStatus({});
}

void ImportPdfPagesDialog::updateStatus(const std::string& error) {
    GtkWidget* status = builder.get("lblSelectionStatus");
    GtkWidget* button = builder.get("btInsert");
    const size_t count = this->grid->getSelectedCount();
    const bool valid = error.empty();

    for (GtkWidget* w: {status, builder.get("entryRange")}) {
        if (valid) {
            gtk_widget_remove_css_class(w, "error");
        } else {
            gtk_widget_add_css_class(w, "error");
        }
    }
    const std::string text =
            valid ? FS(_F("{1} of {2} pages selected. Click to toggle a page, Shift+click for a range.") % count %
                       this->grid->getSelection().size()) :
                    error;
    gtk_label_set_text(GTK_LABEL(status), text.c_str());

    const std::string label = !valid || count == 0 ? _("Insert Pages") :
                              count == 1           ? _("Insert 1 Page") :
                                                     FS(_F("Insert {1} Pages") % count);
    gtk_button_set_label(GTK_BUTTON(button), label.c_str());
    gtk_widget_set_sensitive(button, valid && count > 0);
}

void ImportPdfPagesDialog::confirm() {
    ImportPdfPagesSelection result{this->pdfPath, {}, {}};
    const auto& selection = this->grid->getSelection();
    for (size_t i = 0; i < selection.size(); ++i) {
        if (selection[i]) {
            result.pages.push_back(i);
        }
    }
    result.position =
            static_cast<PdfInsertPosition>(gtk_drop_down_get_selected(GTK_DROP_DOWN(builder.get("ddInsertPosition"))));

    // Closing the window destroys this
    auto cb = std::move(this->callback);
    gtk_window_close(this->window.get());
    cb(result);
}

}  // namespace xoj::popup
