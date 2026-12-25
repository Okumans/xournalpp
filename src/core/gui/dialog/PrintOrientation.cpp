#include "PrintOrientation.h"

#ifdef XOJ_HAS_GTK_UNIX_PRINT

#include <utility>  // for move

#include "control/PrintPages.h"  // for collectRange, orientationOf, readPrintRange

using namespace xoj::popup;

PrintOrientation::PrintOrientation(GtkPrintUnixDialog* dialog, GtkPrintSettings* initialSettings,
                                   std::vector<bool> pageIsLandscape, size_t currentPage):
        dialog(dialog),
        pageIsLandscape(std::move(pageIsLandscape)),
        currentPage(currentPage),
        applied(gtk_page_setup_get_orientation(gtk_print_unix_dialog_get_page_setup(dialog))) {
    // The dialog has no API to show another orientation once it knows the printer
    GObject* child = gtk_widget_get_template_child(GTK_WIDGET(dialog), GTK_TYPE_PRINT_UNIX_DIALOG, "orientation_combo");
    if (GTK_IS_DROP_DOWN(child)) {
        this->dropDown.reset(GTK_WIDGET(child), xoj::util::ref);
        g_signal_connect_swapped(child, "map", G_CALLBACK(+[](PrintOrientation* self) { self->update(); }), this);
    }
    follow(initialSettings);
}

PrintOrientation::~PrintOrientation() {
    if (this->dropDown) {
        g_signal_handlers_disconnect_by_data(this->dropDown.get(), this);
    }
}

void PrintOrientation::update() {
    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_unix_dialog_get_settings(this->dialog),
                                                      xoj::util::adopt);
    follow(settings.get());
}

void PrintOrientation::follow(GtkPrintSettings* settings) {
    GtkPageSetup* setup = gtk_print_unix_dialog_get_page_setup(this->dialog);  // borrowed
    const auto pages = xoj::printing::collectRange(xoj::printing::readPrintRange(settings),
                                                   this->pageIsLandscape.size(), this->currentPage);
    if (pages.empty() || gtk_page_setup_get_orientation(setup) != this->applied) {
        return;
    }
    const auto orientation = xoj::printing::orientationOf(pages, this->pageIsLandscape);
    if (orientation == this->applied) {
        return;
    }
    this->applied = orientation;

    if (!gtk_print_unix_dialog_get_selected_printer(this->dialog)) {
        // A page setup of our own would replace the default paper of the printer, and the dialog makes one when the
        // drop-down changes. This way, it combines that paper with the orientation found here.
        gtk_page_setup_set_orientation(setup, orientation);
        if (this->dropDown) {
            g_signal_handlers_block_matched(this->dropDown.get(), G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr,
                                            this->dialog);
            gtk_drop_down_set_selected(GTK_DROP_DOWN(this->dropDown.get()), orientation);
            g_signal_handlers_unblock_matched(this->dropDown.get(), G_SIGNAL_MATCH_DATA, 0, 0, nullptr, nullptr,
                                              this->dialog);
        }
    } else if (this->dropDown) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(this->dropDown.get()), orientation);  // Same order as the enum
    } else {
        xoj::util::GObjectSPtr<GtkPageSetup> copy(gtk_page_setup_copy(setup), xoj::util::adopt);
        gtk_page_setup_set_orientation(copy.get(), orientation);
        gtk_print_unix_dialog_set_page_setup(this->dialog, copy.get());
    }
}

#endif  // XOJ_HAS_GTK_UNIX_PRINT
