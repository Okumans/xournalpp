#include "UndoRedoController.h"

#include <algorithm>  // for copy, max
#include <cstddef>    // for size_t
#include <iterator>   // for back_insert_iterator, back_...
#include <mutex>      // for unique_lock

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

    Document* doc = control->getDocument();

    // The page of the selection, not the current one: the current page follows the scrolling
    std::unique_lock lock(*doc);
    if (!page) {
        return;
    }
    size_t pageNo = doc->indexOf(page);
    XojPageView* view = control->getWindow()->getXournal()->getViewFor(pageNo);

    if (!view) {
        // The page may have been undone
        return;
    }

    // A dropped selection goes into the selected layer. If the layer of the selection is not that one any more (it may
    // not even be on the page), restoring it would move the elements there, with nothing to undo that
    if (layer != page->getSelectedLayer()) {
        return;
    }

    InsertionOrderRef remainingElements;
    for (const Element* e: elements) {
        // Test, if the element has been removed since
        if (auto pos = layer->indexOf(e); pos != -1) {
            remainingElements.emplace_back(e, pos);
        }
    }
    if (!remainingElements.empty()) {
        auto removedElements = layer->removeElementsAt(remainingElements);
        lock.unlock();  // For all other paths, the lock is released via ~unique_lock()
        auto [sel, bounds] =
                SelectionFactory::createFromFloatingElements(control, page, layer, view, std::move(removedElements));
        control->getWindow()->getXournal()->setSelection(sel.release());
        page->fireRangeChanged(bounds);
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
