#include "RememberedSelection.h"

#include <shared_mutex>  // for shared_lock

#include "control/tools/EditSelection.h"     // for EditSelection
#include "gui/MainWindow.h"                  // for MainWindow
#include "gui/XournalView.h"                 // for XournalView
#include "model/Document.h"                  // for Document
#include "model/Element.h"                   // for Element
#include "model/ElementInsertionPosition.h"  // for InsertionOrderRef
#include "model/Layer.h"                     // for Layer
#include "model/XojPage.h"                   // for XojPage

#include "Control.h"  // for Control

class XojPageView;

RememberedSelection::RememberedSelection(Control& control): control(&control) {
    const EditSelection* selection = control.getWindow()->getXournal()->getSelection();
    if (selection == nullptr) {
        return;
    }
    // It has no layer any more if that has left its page
    if (const Layer* source = selection->getSourceLayer()) {
        this->layer = source->getId();
    }
    this->page = selection->getSourcePage();
    for (const Element* e: selection->getElementsView()) {
        this->elements.insert(e->getElementId());
    }
}

void RememberedSelection::restore() const {
    if (layer == LayerId::NONE) {
        // No layer - no selection
        return;
    }

    // The page of the selection, not the current one: the current page follows the scrolling
    XournalView* xournal = control->getWindow()->getXournal();
    XojPageView* view = nullptr;
    Layer* onPage = nullptr;
    InsertionOrderRef remainingElements;
    {
        Document* doc = control->getDocument();
        std::shared_lock lock(*doc);
        if (!page) {
            return;
        }
        view = xournal->getViewFor(doc->indexOf(page));
        // The page may have been undone. And the layer of the selection may not be the selected one any more, or not
        // even be on the page
        onPage = page->getSelectedLayer();
        if (!view || !onPage || onPage->getId() != layer) {
            return;
        }
        // Those which have been removed since are left out
        Element::Index pos = 0;
        for (const Element* e: onPage->getElementsView()) {
            if (elements.contains(e->getElementId())) {
                remainingElements.emplace_back(e, pos);
            }
            ++pos;
        }
    }

    if (auto sel = SelectionFactory::createFromElementsOnLayer(control, page, onPage, view, remainingElements)) {
        xournal->setSelection(sel.release());
    }
}
