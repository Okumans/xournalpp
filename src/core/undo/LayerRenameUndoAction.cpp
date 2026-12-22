#include "LayerRenameUndoAction.h"

#include <mutex>  // for unique_lock

#include "control/Control.h"
#include "control/layer/LayerController.h"  // for LayerController
#include "model/Document.h"
#include "model/Layer.h"                    // for Layer
#include "model/XojPage.h"                  // for XojPage
#include "undo/UndoAction.h"                // for UndoAction
#include "util/i18n.h"                      // for _

LayerRenameUndoAction::LayerRenameUndoAction(LayerController* layerController, Layer* layer, const std::string& newName,
                                             const std::string& oldName):
        UndoAction("LayerUndoAction"),
        layer(layer),
        layerController(layerController),
        newName(newName),
        oldName(oldName) {}

LayerRenameUndoAction::LayerRenameUndoAction(LayerController* layerController, PageRef page, const std::string& newName,
                                             const std::string& oldName):
        UndoAction("LayerUndoAction"),
        layer(nullptr),
        layerController(layerController),
        newName(newName),
        oldName(oldName) {
    this->page = std::move(page);
}

LayerRenameUndoAction::~LayerRenameUndoAction() = default;

auto LayerRenameUndoAction::getText() -> std::string {
    return this->layer ? _("Rename layer") : _("Rename background");
};

auto LayerRenameUndoAction::undo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        if (layer) {
            layer->setName(oldName);
        } else if (this->page) {
            this->page->setBackgroundName(oldName);
        }
    }
    layerController->fireRebuildLayerMenu();
    return true;
}

auto LayerRenameUndoAction::redo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        if (layer) {
            layer->setName(newName);
        } else if (this->page) {
            this->page->setBackgroundName(newName);
        }
    }
    layerController->fireRebuildLayerMenu();
    return true;
}
