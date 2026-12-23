#include "RenameLayerDialog.h"

#include <memory>  // for allocator, make_unique
#include <string>  // for string

#include <glib-object.h>  // for G_CALLBACK, g_signal_connect
#include <gtk/gtk.h>

#include "control/layer/LayerController.h"  // for LayerController
#include "gui/Builder.h"
#include "model/XojPage.h"               // for XojPage
#include "undo/LayerRenameUndoAction.h"  // for LayerRenameUndoAction
#include "undo/UndoRedoHandler.h"        // for UndoRedoHandler
#include "util/i18n.h"                   // for _

class GladeSearchpath;
class Layer;

constexpr auto UI_FILE = "renameLayerDialog.ui";
constexpr auto UI_DIALOG_NAME = "renameLayerDialog";

RenameLayerDialog::RenameLayerDialog(GladeSearchpath* gladeSearchPath, UndoRedoHandler* undo, LayerController* lc,
                                     Layer* l):
        lc(lc), undo(undo), l(l), targetPage(lc->getCurrentPage()), targetLayerId(lc->getCurrentLayerId()) {
    init(gladeSearchPath, lc->getCurrentLayerName());
}

RenameLayerDialog::RenameLayerDialog(GladeSearchpath* gladeSearchPath, UndoRedoHandler* undo, LayerController* lc,
                                     PageRef page, Layer::Index targetLayerId):
        lc(lc),
        undo(undo),
        l(targetLayerId > 0 && page && targetLayerId <= page->getLayerCount() ? page->getLayers()[targetLayerId - 1] :
                                                                                nullptr),
        targetPage(std::move(page)),
        targetLayerId(targetLayerId) {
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
                                 std::string newName = gtk_editable_get_text(GTK_EDITABLE(self->layerNameEntry));
                                 const std::string oldName = self->lc->getLayerNameById(self->targetLayerId);

                                 if (self->targetLayerId == 0) {
                                     self->undo->addUndoAction(std::make_unique<LayerRenameUndoAction>(
                                             self->lc, self->targetPage, newName, oldName));
                                 } else {
                                     self->undo->addUndoAction(std::make_unique<LayerRenameUndoAction>(
                                             self->lc, self->l, newName, oldName));
                                 }

                                 self->lc->setLayerNameById(self->targetLayerId, newName);
                                 gtk_window_close(self->window.get());
                             }),
                             this);
}
