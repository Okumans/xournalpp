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

#include <vector>  // for vector

#include "model/PageRef.h"  // for PageRef

class Control;
class Layer;
class Element;

class UndoRedoController {
private:
    UndoRedoController(Control* control);
    virtual ~UndoRedoController();

private:
    void before();
    void after();

public:
    /**
     * Rebuilds the selection (if any) around its elements: the frame is recomputed from their current bounds. For
     * changes of the elements made in place, e.g. a width or a head, that grow what has to be painted.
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
     * Layer of the selection before change
     */
    Layer* layer = nullptr;

    /**
     * Page of the selection before change
     */
    PageRef page;

    /**
     * Selected elements
     */
    std::vector<const Element*> elements;
};
