/*
 * Xournal++
 *
 * Undo action for one default-eraser gesture that both cut strokes and deleted whole shapes.
 *
 * The two sub-actions record positions against different layer states, so undoing them one after the other can leave
 * the layer in a different z-order. This action undoes/redoes both and then restores the exact element order the
 * layer had before/after the gesture.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <string>  // for string
#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class Element;
class Layer;

class MixedEraseUndoAction: public UndoAction {
public:
    /// `orderBefore`/`orderAfter`: the elements of `layer`, bottom to top, before and after the gesture
    MixedEraseUndoAction(const PageRef& page, Layer* layer, std::vector<const Element*> orderBefore,
                         std::vector<const Element*> orderAfter, std::unique_ptr<UndoAction> strokeAction,
                         std::unique_ptr<UndoAction> shapeAction);

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

private:
    void restoreOrder(Control* control, const std::vector<const Element*>& order);

    Layer* layer;
    std::vector<const Element*> orderBefore;
    std::vector<const Element*> orderAfter;
    std::unique_ptr<UndoAction> strokeAction;
    std::unique_ptr<UndoAction> shapeAction;
};
