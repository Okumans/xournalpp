/*
 * Xournal++
 *
 * Wrapper for undo / redo stuff, to move out the logic of the main Control class
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <unordered_set>  // for unordered_set

#include "model/Ids.h"      // for ElementId, LayerId
#include "model/PageRef.h"  // for PageRef

class Control;

class UndoRedoController {
private:
    UndoRedoController(Control* control);
    virtual ~UndoRedoController();

private:
    /// keepFocus: the keyboard stays where it is instead of going back to the canvas
    void before(bool keepFocus = false);
    void after();

public:
    /**
     * Rebuilds the selection (if any) around its elements: the frame is recomputed from their current bounds. For
     * changes of the elements made in place, e.g. a width or a head, that grow what has to be painted. The keyboard
     * focus stays where it is (the style row calls it while the user works in it); undo() and redo() give it back to
     * the canvas.
     */
    static void reselect(Control* control);

    static void undo(Control* control);
    static void redo(Control* control);

private:
    /**
     * Controller
     */
    Control* control = nullptr;

    /**
     * Layer of the selection before change (LayerId::NONE: there was no selection)
     */
    LayerId layer = LayerId::NONE;

    /**
     * Page of the selection before change
     */
    PageRef page;

    /**
     * Selected elements. By id: undo and redo may put another object in the place of one, with the same id
     */
    std::unordered_set<ElementId> elements;
};
