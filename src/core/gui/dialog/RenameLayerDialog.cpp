#include "RenameLayerDialog.h"

#include <string>  // for string

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect
#include <gtk/gtk.h>

#include "control/layer/LayerController.h"  // for LayerController
#include "gui/Builder.h"
#include "util/i18n.h"                   // for _

class GladeSearchpath;

constexpr auto UI_FILE = "renameLayerDialog.ui";
constexpr auto UI_DIALOG_NAME = "renameLayerDialog";

RenameLayerDialog::RenameLayerDialog(GladeSearchpath* gladeSearchPath, LayerController* lc, Layer::Index targetLayerId):
        lc(lc), targetLayerId(targetLayerId) {
    init(gladeSearchPath, lc->getLayerNameById(targetLayerId));
}

void RenameLayerDialog::init(GladeSearchpath* gladeSearchPath, const std::string& currentName) {
    Builder builder(gladeSearchPath, UI_FILE);
    window.reset(GTK_WINDOW(builder.get(UI_DIALOG_NAME)));
    layerNameEntry = ADW_ENTRY_ROW(builder.get("layerNameEntry"));

    if (this->targetLayerId == 0) {
        gtk_window_set_title(this->window.get(), _("Rename Background"));
    }
    gtk_editable_set_text(GTK_EDITABLE(layerNameEntry), currentName.c_str());

    gtk_window_set_focus(this->window.get(), GTK_WIDGET(layerNameEntry));
    gtk_editable_select_region(GTK_EDITABLE(layerNameEntry), 0, -1);

    g_signal_connect_swapped(builder.get("btOk"), "clicked", G_CALLBACK(+[](RenameLayerDialog* self) {
                                 self->lc->renameLayer(self->targetLayerId,
                                                       gtk_editable_get_text(GTK_EDITABLE(self->layerNameEntry)));
                                 gtk_window_close(self->window.get());
                             }),
                             this);
}
