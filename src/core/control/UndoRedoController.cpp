#include "UndoRedoController.h"

#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "gui/MainWindow.h"                       // for MainWindow
#include "gui/XournalView.h"                      // for XournalView
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler

#include "Control.h"  // for Control

UndoRedoController::UndoRedoController(Control* control): control(control) {}

UndoRedoController::~UndoRedoController() = default;

/// Undo and redo never run during a gesture: it ends first, by its own rules
static void endRunningGesture(Control* control) {
    if (auto* win = control->getWindow()) {
        win->getXournal()->cancelActiveToolInput();
    }
}

void UndoRedoController::before(bool keepFocus) {
    this->selection.emplace(*this->control);
    this->control->clearSelectionEndText(keepFocus);
}

void UndoRedoController::after() { this->selection->restore(); }

void UndoRedoController::reselect(Control* control) {
    UndoRedoController handler(control);
    handler.before(true);
    handler.after();
}

void UndoRedoController::undo(Control* control) {
    endRunningGesture(control);
    // The same objects are selected afterwards, if they are still there: an open popover of the style bar may stay
    const auto hold = control->getStyleBarController()->holdNotifications();
    UndoRedoController handler(control);
    handler.before();

    control->getUndoRedoHandler()->undo();

    handler.after();
}

void UndoRedoController::redo(Control* control) {
    endRunningGesture(control);
    const auto hold = control->getStyleBarController()->holdNotifications();
    UndoRedoController handler(control);
    handler.before();

    // Ending the gesture may have added a step, after which there is nothing to redo
    if (control->getUndoRedoHandler()->canRedo()) {
        control->getUndoRedoHandler()->redo();
    }

    handler.after();
}
