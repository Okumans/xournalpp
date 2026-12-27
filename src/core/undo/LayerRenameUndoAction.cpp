#include "LayerRenameUndoAction.h"

#include "control/layer/LayerController.h"  // for LayerController
#include "model/Layer.h"                    // for Layer
#include "model/XojPage.h"                  // for XojPage
#include "undo/UndoAction.h"                // for UndoAction
#include "util/i18n.h"                      // for _

LayerRenameUndoAction::LayerRenameUndoAction(LayerController* layerController, Layer* layer, const std::string& newName,
                                             std::optional<std::string> oldName):
        UndoAction("LayerUndoAction"),
        layer(layer),
        layerController(layerController),
        newName(newName),
        oldName(std::move(oldName)) {}

LayerRenameUndoAction::LayerRenameUndoAction(LayerController* layerController, PageRef page, const std::string& newName,
                                             std::optional<std::string> oldName):
        UndoAction("LayerUndoAction"),
        layer(nullptr),
        layerController(layerController),
        newName(newName),
        oldName(std::move(oldName)) {
    this->page = std::move(page);
}

LayerRenameUndoAction::~LayerRenameUndoAction() = default;

auto LayerRenameUndoAction::getText() -> std::string {
    return this->layer ? _("Rename layer") : _("Rename background");
};

auto LayerRenameUndoAction::takeBack(const DocumentWrite& write) -> bool {
    if (layer) {
        oldName ? layer->setName(write, *oldName) : layer->resetName(write);
    } else if (this->page) {
        oldName ? this->page->setBackgroundName(write, *oldName) : this->page->resetBackgroundName(write);
    }
    return true;
}

auto LayerRenameUndoAction::repeat(const DocumentWrite& write) -> bool {
    if (layer) {
        layer->setName(write, newName);
    } else if (this->page) {
        this->page->setBackgroundName(write, newName);
    }
    return true;
}

void LayerRenameUndoAction::tell(Control*) { layerController->fireRebuildLayerMenu(); }
