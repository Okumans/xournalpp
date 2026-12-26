#include "UndoRedoController.h"

#include <algorithm>  // for copy, max
#include <cstddef>    // for size_t
#include <iterator>   // for back_insert_iterator, back_...
#include <shared_mutex>  // for shared_lock

#include "control/tools/EditSelection.h"  // for EditSelection
#include "gui/MainWindow.h"               // for MainWindow
#include "gui/XournalView.h"              // for XournalView
#include "model/Document.h"               // for Document
#include "model/ElementInsertionPosition.h"
#include "model/Layer.h"           // for Layer
#include "model/PageRef.h"         // for PageRef
#include "model/XojPage.h"         // for XojPage
#include "undo/UndoRedoHandler.h"  // for UndoRedoHandler

#include "Control.h"  // for Control

class XojPageView;

UndoRedoController::UndoRedoController(Control* control): control(control) {}

UndoRedoController::~UndoRedoController() = default;

/// Undo and redo never run during a gesture: it ends first, by its own rules
static void endRunningGesture(Control* control) {
    if (auto* win = control->getWindow()) {
        win->getXournal()->cancelActiveToolInput();
    }
}

void UndoRedoController::before(bool keepFocus) {
    EditSelection* selection = control->getWindow()->getXournal()->getSelection();
    if (selection != nullptr) {
        layer = selection->getSourceLayer();
        page = selection->getSourcePage();
        elements = selection->getElementsView().clone();
    }

    control->clearSelectionEndText(keepFocus);
}

void UndoRedoController::after() {
    // Restore selection, if any

    if (layer == nullptr) {
        // No layer - no selection
        return;
    }

    // The page of the selection, not the current one: the current page follows the scrolling
    XournalView* xournal = control->getWindow()->getXournal();
    XojPageView* view = nullptr;
    {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        if (!page) {
            return;
        }
        view = xournal->getViewFor(doc->indexOf(page));
        // The page may have been undone. And the layer of the selection may not be the selected one any more, or not
        // even be on the page
        if (!view || layer != page->getSelectedLayer()) {
            return;
        }
    }

    InsertionOrderRef remainingElements;
    remainingElements.reserve(elements.size());
    for (const Element* e: elements) {
        remainingElements.emplace_back(e, Element::InvalidIndex);
    }
    // Those which have been removed since are left out
    if (auto sel = SelectionFactory::createFromElementsOnLayer(control, page, layer, view, remainingElements)) {
        xournal->setSelection(sel.release());
    }
}

void UndoRedoController::reselect(Control* control) {
    UndoRedoController handler(control);
    handler.before(true);
    handler.after();
}

void UndoRedoController::undo(Control* control) {
    endRunningGesture(control);
    UndoRedoController handler(control);
    handler.before();

    control->getUndoRedoHandler()->undo();

    handler.after();
}

void UndoRedoController::redo(Control* control) {
    endRunningGesture(control);
    UndoRedoController handler(control);
    handler.before();

    // Ending the gesture may have added a step, after which there is nothing to redo
    if (control->getUndoRedoHandler()->canRedo()) {
        control->getUndoRedoHandler()->redo();
    }

    handler.after();
}
