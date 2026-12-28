#include "SelectOnPage.h"

#include <cstddef>  // for size_t

#include "control/Control.h"                // for Control
#include "control/layer/LayerController.h"  // for LayerController
#include "control/tools/EditSelection.h"    // for EditSelection, SelectionFactory
#include "gui/PageView.h"                   // for XojPageView
#include "gui/PageViewFindObjectHelper.h"   // for SelectObject
#include "gui/XournalView.h"                // for XournalView

#include "Selector.h"  // for Selector

namespace xoj::select {

bool selectAt(XojPageView& view, double x, double y, bool add, bool allLayers) {
    SelectObject select(&view);
    if (add && view.getXournal()->getSelection()) {
        return select.atAggregate(x, y);
    }
    return select.at(x, y, allLayers);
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
            control->getLayerController()->switchToLay(layer);  // An area on all layers may have found another one
            xournal->setSelection(
                    SelectionFactory::createFromElementsOnActiveLayer(control, page, &view, area.releaseElements())
                            .release());
        }
    } else if (area.userTapped(xournal->getZoom())) {
        selectAt(view, x, y, add, area.isMultiLayerSelection());
    }
}

}  // namespace xoj::select
