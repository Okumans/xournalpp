#include "PrintPagesTab.h"

#ifdef XOJ_HAS_GTK_UNIX_PRINT

#include <string>   // for string
#include <utility>  // for move
#include <vector>   // for vector

#include "control/PrintPages.h"      // for collectRange, isInPageSet, readPrintRange, writeSelection
#include "util/PlaceholderString.h"  // for PlaceholderString
#include "util/i18n.h"               // for FS, _, _F

using namespace xoj::popup;

PrintPagesTab::PrintPagesTab(GtkPrintUnixDialog* dialog, GtkPrintSettings* initialSettings,
                             GladeSearchpath* gladeSearchPath, Document* doc, Settings* settings, size_t pageCount,
                             size_t currentPage):
        dialog(dialog),
        initialSettings(initialSettings, xoj::util::ref),
        pageCount(pageCount),
        currentPage(currentPage),
        picker(gladeSearchPath, doc, settings, pageCount, currentPage, [this] {
            writeToDialog();
            update();
        }) {
    GtkWidget* pane = this->picker.getWidget();
    g_signal_connect(pane, "map", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* self = static_cast<PrintPagesTab*>(d);
                         self->shown = true;
                         self->readFromDialog();
                     }),
                     this);
    g_signal_connect(pane, "unmap", G_CALLBACK(+[](GtkWidget*, gpointer d) {
                         auto* self = static_cast<PrintPagesTab*>(d);
                         self->shown = false;
                         self->updatePrintButton();
                     }),
                     this);
    // The dialog makes the button sensitive whenever it hears of the printer, for example of its status
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    this->printButton.reset(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK), xoj::util::ref);
    G_GNUC_END_IGNORE_DEPRECATIONS
    this->buttonHandlerId =
            g_signal_connect_swapped(this->printButton.get(), "notify::sensitive", G_CALLBACK(+[](PrintPagesTab* self) {
                                         if (self->printBlocked) {
                                             gtk_widget_set_sensitive(self->printButton.get(), false);
                                         }
                                     }),
                                     this);
    gtk_print_unix_dialog_add_custom_tab(dialog, pane, gtk_label_new(_("Pages")));
}

PrintPagesTab::~PrintPagesTab() {
    g_signal_handler_disconnect(this->printButton.get(), this->buttonHandlerId);
    // The pane may stay in the dialog
    g_signal_handlers_disconnect_by_data(this->picker.getWidget(), this);
}

void PrintPagesTab::readFromDialog() {
    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_unix_dialog_get_settings(this->dialog),
                                                      xoj::util::adopt);
    this->pageSet = gtk_print_settings_get_page_set(settings.get());

    const auto range = xoj::printing::readPrintRange(settings.get());
    const auto before = this->picker.getSelection();
    if (range.pages == GTK_PRINT_PAGES_ALL) {
        this->picker.setChoice({PageChoice::Scope::ALL});
    } else {
        this->picker.setChoice(PageChoice::ofPages(
                xoj::printing::collectRange(range, this->pageCount, this->currentPage), this->pageCount));
    }
    if (this->picker.getSelection() != before) {
        this->picker.scrollToSelection();
    }
    update();
}

void PrintPagesTab::writeToDialog() {
    const PageChoice& choice = this->picker.getChoice();
    if (this->picker.getSelectedCount() == 0) {
        return;
    }

    // Setting the range means setting everything. What the dialog does not know (yet), such as the options of a
    // printer that it is still looking for, comes from the settings it has started with.
    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_settings_copy(this->initialSettings.get()),
                                                      xoj::util::adopt);
    xoj::util::GObjectSPtr<GtkPrintSettings> current(gtk_print_unix_dialog_get_settings(this->dialog),
                                                     xoj::util::adopt);
    if (!gtk_print_unix_dialog_get_selected_printer(this->dialog)) {
        gtk_print_settings_set_printer(current.get(), gtk_print_settings_get_printer(this->initialSettings.get()));
    }
    gtk_print_settings_foreach(
            current.get(),
            +[](const char* key, const char* value, gpointer d) {
                gtk_print_settings_set(static_cast<GtkPrintSettings*>(d), key, value);
            },
            settings.get());

    if (choice.scope == PageChoice::Scope::ALL) {
        gtk_print_settings_set_print_pages(settings.get(), GTK_PRINT_PAGES_ALL);
    } else {
        xoj::printing::writeSelection(settings.get(), this->picker.getSelection());
    }

    // The dialog moves the focus to its range entry, which is not on screen
    GtkWidget* focus = gtk_window_get_focus(GTK_WINDOW(this->dialog));
    gtk_print_unix_dialog_set_settings(this->dialog, settings.get());
    gtk_window_set_focus(GTK_WINDOW(this->dialog), focus);
}

void PrintPagesTab::update() {
    const auto& selection = this->picker.getSelection();
    size_t count = 0;
    for (size_t p = 0; p < selection.size(); ++p) {
        if (selection[p] && xoj::printing::isInPageSet(this->pageSet, p)) {
            ++count;
        }
    }
    // The page set is chosen in another tab
    const char* text = this->pageSet == GTK_PAGE_SET_ODD  ? _("{1} of {2} pages (odd pages only)") :
                       this->pageSet == GTK_PAGE_SET_EVEN ? _("{1} of {2} pages (even pages only)") :
                                                            _("{1} of {2} pages");
    this->picker.setSummary(FS(FORMAT_STR(text) % count % this->pageCount));

    this->nothingToPrint = count == 0;
    updatePrintButton();
}

void PrintPagesTab::updatePrintButton() {
    const bool block = this->shown && this->nothingToPrint;
    if (block == this->printBlocked) {
        return;
    }
    this->printBlocked = block;
    GtkPrinter* printer = gtk_print_unix_dialog_get_selected_printer(this->dialog);
    const bool printerReady = printer && gtk_printer_has_details(printer) && gtk_printer_is_accepting_jobs(printer);
    gtk_widget_set_sensitive(this->printButton.get(), !block && printerReady);
}

#endif  // XOJ_HAS_GTK_UNIX_PRINT
