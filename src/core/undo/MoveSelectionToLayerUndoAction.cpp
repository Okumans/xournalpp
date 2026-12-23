#include "MoveSelectionToLayerUndoAction.h"

#include <memory>  // for __shared_ptr_access, __shared_pt...
#include <mutex>   // for unique_lock

#include <glib.h>  // for g_warning

#include "control/Control.h"
#include "model/Document.h"
#include "model/Element.h"           // for Element, ELEMENT_IMAGE, ELEMENT_...
#include "model/Layer.h"             // for Layer
#include "model/PageRef.h"           // for PageRef
#include "model/XojPage.h"           // for XojPage
#include "undo/UndoAction.h"         // for UndoAction
#include "util/i18n.h"               // for _

MoveSelectionToLayerUndoAction::MoveSelectionToLayerUndoAction(const PageRef& page, LayerController* layerController, Layer* oldLayer, size_t oldLayerNo, size_t newLayerNo):
        UndoAction("MoveSelectionToLayerUndoAction"),
        layerController(layerController),
        oldLayer(oldLayer),
        oldLayerNo(oldLayerNo),
        newLayerNo(newLayerNo) {
    this->page = page;
}

auto MoveSelectionToLayerUndoAction::getText() -> std::string { return _("Move selection to layer"); }

auto MoveSelectionToLayerUndoAction::undo(Control* control) -> bool {
    if (places.empty()) {
        return false;
    }

    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->places = this->newLayer->moveElementsTo(*this->oldLayer, this->places);
    }

    if (this->layerController) {
        this->layerController->switchToLay(oldLayerNo + 1);
    }
    this->undone = true;
    return true;
}

auto MoveSelectionToLayerUndoAction::redo(Control* control) -> bool {
    if (places.empty()) {
        return false;
    }

    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->places = this->oldLayer->moveElementsTo(*this->newLayer, this->places);
    }

    if (this->layerController) {
        this->layerController->switchToLay(newLayerNo + 1);
    }
    this->undone = false;
    return true;
}

void MoveSelectionToLayerUndoAction::addElement(Layer* newLayer, const Element* e, Element::Index oldPos) {
    this->newLayer = newLayer;
    this->places.emplace_back(e, oldPos);
}
