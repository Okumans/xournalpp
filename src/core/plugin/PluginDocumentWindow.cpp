#include "PluginDocumentWindow.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <shared_mutex>   // for shared_lock
#include <unordered_set>  // for unordered_set

#include "control/Control.h"                 // for Control
#include "control/edit/WindowWork.h"         // for WindowWork
#include "control/pages/PageController.h"    // for PageController
#include "control/tools/EditSelection.h"     // for EditSelection, SelectionFactory
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/XournalView.h"                 // for XournalView
#include "model/Document.h"                  // for Document
#include "model/ElementInsertionPosition.h"  // for InsertionOrderRef
#include "model/Layer.h"                     // for Layer
#include "model/XojPage.h"                   // for XojPage

#include "PluginPermissions.h"  // for PluginCallScope

namespace xoj::plugin {

void PluginDocumentWindow::settle() {
    if (control.getWindow() && PluginCallScope::isUserCallActive(&control)) {
        control.getWindow()->getXournal()->endTextAllPages();
    }
}

PageId PluginDocumentWindow::getCurrentPage() const {
    const PageRef page = control.getWindow() ? control.getCurrentPage() : nullptr;
    return page ? page->getId() : PageId::NONE;
}

std::vector<PageId> PluginDocumentWindow::getSelectedPages() const {
    std::vector<PageId> ids;
    if (!control.getWindow()) {
        return ids;
    }
    const std::vector<size_t> numbers = control.getPageController().selectedPages();
    const Document& doc = *control.getDocument();
    const std::shared_lock lock(doc);
    for (const size_t number: numbers) {
        ids.push_back(doc.getPage(number)->getId());
    }
    return ids;
}

std::vector<ElementId> PluginDocumentWindow::getSelection() const {
    std::vector<ElementId> ids;
    const EditSelection* selection = control.getWindow() ? control.getWindow()->getXournal()->getSelection() : nullptr;
    if (!selection) {
        return ids;
    }
    std::unordered_set<ElementId> selected;
    for (const Element* e: selection->getElementsView()) {
        selected.insert(e->getElementId());
    }
    // The selection has them in the order in which they were chosen
    const std::shared_lock lock(*control.getDocument());
    if (const Layer* layer = selection->getSourceLayer()) {
        for (const Element* e: layer->getElementsView()) {
            if (selected.contains(e->getElementId())) {
                ids.push_back(e->getElementId());
            }
        }
    }
    return ids;
}

auto PluginDocumentWindow::select(PageId pageId, LayerId layerId, const std::vector<ElementId>& elements) -> Selected {
    settle();
    const xoj::edit::WindowWork work(control);
    if (work.isGestureHoldingElements() || work.getOpenText()) {
        return Selected::BUSY;
    }
    XournalView* xournal = control.getWindow()->getXournal();
    if (elements.empty()) {
        xournal->clearSelection();
        return Selected::DONE;
    }
    PageRef page;
    XojPageView* view = nullptr;
    Layer* layer = nullptr;
    InsertionOrderRef places;
    {
        const Document& doc = *control.getDocument();
        const std::shared_lock lock(doc);
        size_t number = 0;
        while (number < doc.getPageCount() && doc.getPage(number)->getId() != pageId) {
            ++number;
        }
        if (number == doc.getPageCount()) {
            return Selected::NOT_IN_USE;
        }
        page = doc.getPage(number);
        view = xournal->getViewFor(number);
        layer = page->getSelectedLayer();
        if (!view || !layer || layer->getId() != layerId) {
            return Selected::NOT_IN_USE;
        }
        const std::unordered_set<ElementId> wanted(elements.begin(), elements.end());
        Element::Index pos = 0;
        for (const Element* e: layer->getElementsView()) {
            if (wanted.contains(e->getElementId())) {
                places.emplace_back(e, pos);
            }
            ++pos;
        }
    }
    if (auto selection = SelectionFactory::createFromElementsOnLayer(&control, page, layer, view, places)) {
        xournal->setSelection(selection.release());
    }
    return Selected::DONE;
}

}  // namespace xoj::plugin

#endif
