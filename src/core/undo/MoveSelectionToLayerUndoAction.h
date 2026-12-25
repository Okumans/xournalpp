/*
 * Xournal++
 *
 * Undo action for moving selection between layers
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "control/layer/LayerController.h"  // for LayerController
#include "model/Element.h"                  // for Element
#include "model/ElementInsertionPosition.h"
#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class Layer;

class MoveSelectionToLayerUndoAction: public UndoAction {
public:
    MoveSelectionToLayerUndoAction(const PageRef& page, LayerController* layerController, Layer* oldLayer, size_t oldLayerNo, size_t newLayerNo);

public:
    bool undo(Control* control) override;
    bool redo(Control* control) override;

    /// An element of the selection, which goes to `newLayer`, and its position on the old layer
    void addElement(Layer* newLayer, const Element* e, Element::Index oldPos);

    std::string getText() override;

private:
    Layer* newLayer = nullptr;
    InsertionOrderRef places;  ///< where the elements go on the layer they are not on
    LayerController* layerController;
    Layer* oldLayer;
    size_t oldLayerNo;
    size_t newLayerNo;
};
