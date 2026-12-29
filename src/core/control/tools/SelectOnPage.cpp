#include "SelectOnPage.h"

#include <algorithm>     // for find
#include <cstddef>       // for size_t
#include <shared_mutex>  // for shared_lock

#include "control/Control.h"                // for Control
#include "control/interaction/PickAt.h"     // for pickAt, pickLayers
#include "control/layer/LayerController.h"  // for LayerController
#include "control/tools/EditSelection.h"    // for EditSelection, SelectionFactory
#include "gui/PageView.h"                   // for XojPageView
#include "gui/PageViewFindObjectHelper.h"   // for SelectObject
#include "gui/XournalView.h"                // for XournalView
#include "model/Document.h"                 // for Document

#include "Selector.h"  // for Selector

namespace xoj::select {

bool selectAt(XojPageView& view, double x, double y, bool add, bool allLayers) {
    SelectObject select(&view);
    if (add && view.getXournal()->getSelection()) {
        return select.atAggregate(x, y);
    }
    return select.at(x, y, allLayers);
}

bool addTopmostAt(XojPageView& view, double x, double y) {
    XournalView* xournal = view.getXournal();
    Control* control = xournal->getControl();
    EditSelection* selection = xournal->getSelection();
    const PageRef page = view.getPage();
    if (!selection || selection->getSourcePage() != page) {
        return false;
    }
    const Element* found = nullptr;
    {
        std::shared_lock lock(*control->getDocument());
        const auto layers = xoj::interaction::pickLayers(*page, false);
        const xoj::interaction::HitContext ctx{xournal->getZoom(), xoj::interaction::HitPurpose::Pick};
        found = xoj::interaction::pickAt(layers, x, y, ctx).element;
    }
    const auto selected = selection->getElementsView();
    if (!found || std::find(selected.begin(), selected.end(), found) != selected.end()) {
        return false;
    }
    xournal->setSelection(
            SelectionFactory::addElementsFromActiveLayer(control, selection, {InsertionPositionRef(found)}).release());
    view.repaintPage();
    return true;
}

void selectArea(XojPageView& view, Selector& area, double x, double y, bool add) {
    XournalView* xournal = view.getXournal();
    Control* control = xournal->getControl();
    const PageRef page = view.getPage();
    const bool aggregate = add && xournal->getSelection();

    if (const size_t layer = area.finalize(page, aggregate, control->getDocument())) {
        if (aggregate) {
            const auto elements = area.releaseElements();
            xournal->setSelection(
                    SelectionFactory::addElementsFromActiveLayer(control, xournal->getSelection(), elements).release());
        } else {
            control->getLayerController()->switchToLay(page,
                                                       layer);  // An area on all layers may have found another one
            xournal->setSelection(
                    SelectionFactory::createFromElementsOnActiveLayer(control, page, &view, area.releaseElements())
                            .release());
        }
    } else if (area.userTapped(xournal->getZoom())) {
        selectAt(view, x, y, add, area.isMultiLayerSelection());
    }
}

}  // namespace xoj::select
