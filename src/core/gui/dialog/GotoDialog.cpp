#include "GotoDialog.h"

#include <memory>  // for allocator

#include "gui/Builder.h"


class GladeSearchpath;

constexpr auto UI_FILE = "goto.ui";
constexpr auto UI_DIALOG_NAME = "gotoDialog";

using namespace xoj::popup;

GotoDialog::GotoDialog(GladeSearchpath* gladeSearchPath, size_t initialPage, size_t maxPage,
                       std::function<void(size_t)> callback):
        callback(callback) {
    Builder builder(gladeSearchPath, UI_FILE);
    this->window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    this->spinButton = GTK_SPIN_BUTTON(builder.get("spinPage"));
    gtk_spin_button_set_range(this->spinButton, 1, static_cast<double>(maxPage));
    gtk_spin_button_set_value(this->spinButton, static_cast<double>(initialPage + 1));
    gtk_editable_select_region(GTK_EDITABLE(this->spinButton), 0, -1);  // Select the entire content

    g_signal_connect_swapped(builder.get("btCancel"), "clicked", G_CALLBACK(gtk_window_close), this->window.get());
    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(+[](GotoDialog* self) { self->accept(); }),
                             this);

    // Submit from the spin button on the same Enter press that commits the typed number.
    auto* keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed",
                     G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType state,
                                    gpointer data) -> gboolean {
                         if ((state & gtk_accelerator_get_default_mod_mask()) == 0 &&
                             (key == GDK_KEY_Return || key == GDK_KEY_KP_Enter || key == GDK_KEY_ISO_Enter)) {
                             static_cast<GotoDialog*>(data)->accept();
                             return true;
                         }
                         return false;
                     }),
                     this);
    gtk_widget_add_controller(GTK_WIDGET(this->spinButton), keys);
}

GotoDialog::~GotoDialog() = default;

void GotoDialog::accept() {
    gtk_spin_button_update(this->spinButton);
    this->callback(static_cast<size_t>(gtk_spin_button_get_value(this->spinButton)));
    gtk_window_close(this->window.get());
}
