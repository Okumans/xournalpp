/*
 * Xournal++
 *
 * The clipboard commands in the main window
 *
 * @license GNU GPLv2 or later
 */

#include "WindowClipboardUi.h"

#include <limits>  // for numeric_limits

#include "control/Control.h"                 // for Control
#include "control/actions/ActionDatabase.h"  // for ActionDatabase
#include "control/tools/EditSelection.h"     // for EditSelection
#include "control/zoom/ZoomControl.h"        // for ZoomControl
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/XournalView.h"                 // for XournalView
#include "util/XojMsgBox.h"                  // for XojMsgBox

WindowClipboardUi::WindowClipboardUi(Control& control): control(control) {}

bool WindowClipboardUi::copyFromEditor() {
    auto* win = control.getWindow();
    return win && win->getXournal()->copy();
}

bool WindowClipboardUi::cutFromEditor() {
    auto* win = control.getWindow();
    return win && win->getXournal()->cut();
}

bool WindowClipboardUi::pasteIntoEditor() {
    auto* win = control.getWindow();
    return win && win->getXournal()->paste();
}

size_t WindowClipboardUi::currentPage() const { return control.getCurrentPageNo(); }

bool WindowClipboardUi::isShown(size_t page) const {
    auto* win = control.getWindow();
    return win && win->getXournal()->getViewFor(page);
}

void WindowClipboardUi::getPasteTarget(double& x, double& y) const {
    if (auto* win = control.getWindow()) {
        win->getXournal()->getPasteTarget(x, y);
    }
}

double WindowClipboardUi::zoom100() const { return control.getZoomControl()->getZoom100Value(); }

std::unique_ptr<EditSelection> WindowClipboardUi::newSelection(const PageRef& page, Layer* layer, size_t pageNo) {
    auto* win = control.getWindow();
    XojPageView* view = win ? win->getXournal()->getViewFor(pageNo) : nullptr;
    return view ? std::make_unique<EditSelection>(&control, page, layer, view) : nullptr;
}

void WindowClipboardUi::setSelection(std::unique_ptr<EditSelection> selection) {
    control.getWindow()->getXournal()->setSelection(selection.release());
}

void WindowClipboardUi::selectElement(const PageRef& page, Layer* layer, size_t pageNo, Element* element) {
    auto* win = control.getWindow();
    XojPageView* view = win ? win->getXournal()->getViewFor(pageNo) : nullptr;
    if (!view) {
        return;
    }
    setSelection(SelectionFactory::createFromElementOnLayer(&control, page, layer, view, element,
                                                            std::numeric_limits<Element::Index>::max()));
}

void WindowClipboardUi::deleteSelection() { control.deleteSelection(); }

void WindowClipboardUi::setActionEnabled(Action action, bool enabled) {
    control.getActionDatabase()->enableAction(action, enabled);
}

void WindowClipboardUi::showError(const std::string& message) {
    XojMsgBox::showErrorToUser(control.getGtkWindow(), message);
}
