/*
 * Xournal++
 *
 * Undo action for delete (eraser, delete)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string

#include "model/Element.h"  // for Element
#include "model/ElementInsertionPosition.h"
#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class Layer;

class AddUndoAction: public UndoAction {
public:
    AddUndoAction(const PageRef& page, Layer* layer, bool eraser);

public:
    bool undo(Control* control) override;
    bool redo(Control* control) override;

    /// An element which is, or is about to be, on the layer. Undo notes where it is, for redo
    void addElement(Element* e);

    std::string getText() override;

private:
    Layer* layer;
    InsertionOrderRef elements{};  ///< with their positions once undone
    InsertionOrder removed{};      ///< owns the elements while undone
    bool eraser = false;
};
