#include "WindowToolUi.h"

#include <utility>  // for move

#include "control/Control.h"                      // for Control
#include "control/LatexController.h"              // for LatexController
#include "control/actions/ActionDatabase.h"       // for ActionDatabase
#include "control/stylebar/StyleBarController.h"  // for StyleBarController
#include "control/tools/EditSelection.h"          // for SelectionFactory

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

void WindowToolUi::recolorTexImages(const PageRef& page, Layer* layer, std::vector<TexImage*> images, Color color,
                                    xoj::util::GObjectSPtr<GCancellable> cancellable) {
    LatexController::recolorTexImages(&control, page, layer, std::move(images), color, std::move(cancellable));
}
