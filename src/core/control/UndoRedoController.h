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

#include <optional>  // for optional

#include "RememberedSelection.h"  // for RememberedSelection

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

    /// As it was before the change
    std::optional<RememberedSelection> selection;
};
