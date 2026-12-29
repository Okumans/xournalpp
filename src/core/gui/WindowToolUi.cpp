#include "WindowToolUi.h"

#include <utility>  // for move
#include <variant>  // for visit

#include "control/Control.h"                      // for Control
#include "control/LatexController.h"              // for LatexController
#include "control/UndoRedoController.h"           // for UndoRedoController
#include "control/actions/ActionDatabase.h"       // for ActionDatabase
#include "control/align/AlignController.h"        // for AlignController
#include "control/settings/Settings.h"            // for Settings
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelection.h"          // for SelectionFactory
#include "util/XojMsgBox.h"                       // for XojMsgBox

#include "MainWindow.h"       // for MainWindow
#include "StatusLine.h"       // for StatusLine
#include "XournalView.h"      // for XournalView
#include "XournalppCursor.h"  // for XournalppCursor

WindowToolUi::WindowToolUi(Control& control): control(control) {}

auto WindowToolUi::hasActions() const -> bool { return control.getActionDatabase() != nullptr; }

void WindowToolUi::setActionVariant(Action action, GVariant* state) {
    control.getActionDatabase()->setActionState(action, state);
}

void WindowToolUi::setActionEnabled(Action action, bool enabled) {
    control.getActionDatabase()->enableAction(action, enabled);
}

void WindowToolUi::updateToolStatus() {
    if (auto* statusLine = control.getStatusLine()) {
        statusLine->updateTool();
    }
}

void WindowToolUi::updateStyleBars() { control.getStyleBarController()->notifyChanged(); }

void WindowToolUi::updateCursor() {
    if (auto* cursor = control.getCursor()) {
        cursor->updateCursor();
    }
}

auto WindowToolUi::hasCanvas() const -> bool { return control.getWindow() != nullptr; }

auto WindowToolUi::selection() const -> EditSelection* {
    MainWindow* win = control.getWindow();
    XournalView* xournal = win ? win->getXournal() : nullptr;
    return xournal ? xournal->getSelection() : nullptr;
}

auto WindowToolUi::textEditor() const -> TextEditor* { return control.getTextEditor(); }

void WindowToolUi::clearSelection() { control.clearSelection(); }

void WindowToolUi::clearSelectionEndText() { control.clearSelectionEndText(); }

void WindowToolUi::selectElement(const PageRef& page, Layer* layer, Element* element) {
    MainWindow* win = control.getWindow();
    if (!win) {
        return;
    }
    XournalView* xournal = win->getXournal();
    if (XojPageView* view = xournal->getViewFor(page)) {
        auto selection = SelectionFactory::createFromElementOnLayer(&control, page, layer, view, element);
        xournal->setSelection(selection.release());
    }
}

void WindowToolUi::cancelToolInput() {
    if (MainWindow* win = control.getWindow(); win && win->getXournal()) {
        win->getXournal()->cancelActiveToolInput();
    }
}

void WindowToolUi::dropGesturesOf(const xoj::canvastool::CanvasTool& tool) {
    if (MainWindow* win = control.getWindow(); win && win->getXournal()) {
        win->getXournal()->dropGesturesOf(tool);
    }
}

void WindowToolUi::endTextAllPages() {
    if (MainWindow* win = control.getWindow()) {
        win->getXournal()->endTextAllPages();
    }
}

void WindowToolUi::endLinkAllPages() {
    if (MainWindow* win = control.getWindow()) {
        win->getXournal()->endLinkAllPages();
    }
}

void WindowToolUi::endSplineAllPages() {
    if (MainWindow* win = control.getWindow()) {
        win->getXournal()->endSplineAllPages();
    }
}

void WindowToolUi::resetShapeRecognizers() {
    if (MainWindow* win = control.getWindow()) {
        win->getXournal()->resetShapeRecognizers();
    }
}

void WindowToolUi::reorderSelection(xoj::stylebar::OrderChange change) {
    control.reorderSelection(static_cast<EditSelection::OrderChange>(change));
}

auto WindowToolUi::alignOffer() const -> xoj::align::AlignOffer { return control.getAlignController().offer(); }

void WindowToolUi::align(const xoj::align::AlignCommand& command) {
    // Through the actions: they are off while a job blocks editing
    struct Fire {
        ActionDatabase& actions;
        void operator()(xoj::align::AlignEdge edge) { actions.fireActivateAction(Action::ALIGN_SELECTION, edge); }
        void operator()(xoj::align::SpaceAxis axis) { actions.fireActivateAction(Action::SPACE_SELECTION, axis); }
        void operator()(xoj::align::AlignTo target) { actions.fireActivateAction(Action::ALIGN_TO, target); }
    };
    std::visit(Fire{*control.getActionDatabase()}, command);
}

void WindowToolUi::reselect() { UndoRedoController::reselect(&control); }

void WindowToolUi::recolorLater(const PageRef& page, std::vector<const Element*> elements, Color color,
                                xoj::util::GObjectSPtr<GCancellable> cancellable) {
    LatexController::recolor({.alive = control.getAliveToken(),
                              .doc = *control.getDocument(),
                              .undoRedo = *control.getUndoRedoHandler(),
                              .settings = control.getSettings()->latexSettings,
                              .ui = *this},
                             page, elements, color, std::move(cancellable));
}

void WindowToolUi::showError(const std::string& message) {
    XojMsgBox::showErrorToUser(control.getGtkWindow(), message);
}
