#include "WindowPageNavigation.h"

#include "control/Control.h"                    // for Control
#include "control/ScrollHandler.h"              // for ScrollHandler
#include "control/actions/ActionDatabase.h"     // for ActionDatabase
#include "gui/menus/menubar/Menubar.h"          // for Menubar
#include "gui/menus/menubar/PageTypeSubmenu.h"  // for PageTypeSubmenu
#include "gui/sidebar/Sidebar.h"                // for Sidebar
#include "util/XojMsgBox.h"                     // for XojMsgBox

#include "MainWindow.h"          // for MainWindow
#include "PdfFloatingToolbox.h"  // for PdfFloatingToolbox
#include "XournalView.h"         // for XournalView
#include "XournalppCursor.h"     // for XournalppCursor

WindowPageNavigation::WindowPageNavigation(Control& control): control(control) {}

auto WindowPageNavigation::currentPage() const -> size_t { return control.getCurrentPageNo(); }

auto WindowPageNavigation::selectedPages() const -> std::vector<size_t> {
    const Sidebar* sidebar = control.getSidebar();
    return sidebar ? sidebar->getSelectedPages() : std::vector<size_t>{};
}

void WindowPageNavigation::finishInput() {
    control.settleForSaving();
    if (auto* win = control.getWindow()) {
        win->getPdfToolbox()->userCancelSelection();  // The marked words belong to the background
    }
}

void WindowPageNavigation::endSelection() { control.clearSelectionEndText(); }

void WindowPageNavigation::scrollToPage(size_t page) { control.getScrollHandler()->scrollToPage(page); }

void WindowPageNavigation::selectPage(size_t page) { control.firePageSelected(page); }

void WindowPageNavigation::updatePageNumbers() {
    if (auto* win = control.getWindow()) {
        win->getXournal()->forceUpdatePagenumbers();
    }
}

void WindowPageNavigation::updateCursor() { control.getCursor()->updateCursor(); }

void WindowPageNavigation::showPageType(const PageType& type) {
    if (auto* win = control.getWindow()) {
        win->getMenubar()->getPageTypeSubmenu().setSelectedPT(type);
    }
}

void WindowPageNavigation::setActionEnabled(Action action, bool enabled) {
    if (auto* actions = control.getActionDatabase()) {  // Without a window, there are no actions
        actions->enableAction(action, enabled);
    }
}

void WindowPageNavigation::showError(const std::string& message) {
    XojMsgBox::showErrorToUser(control.getGtkWindow(), message);
}
