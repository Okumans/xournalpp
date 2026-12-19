#include "MixedEraseUndoAction.h"

#include <algorithm>      // for stable_sort
#include <cstddef>        // for size_t
#include <mutex>          // for unique_lock
#include <unordered_map>  // for unordered_map
#include <utility>        // for move

#include "control/Control.h"
#include "model/Document.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/XojPage.h"

MixedEraseUndoAction::MixedEraseUndoAction(const PageRef& page, Layer* layer, std::vector<const Element*> orderBefore,
                                           std::vector<const Element*> orderAfter,
                                           std::unique_ptr<UndoAction> strokeAction,
                                           std::unique_ptr<UndoAction> shapeAction):
        UndoAction("MixedEraseUndoAction"),
        layer(layer),
        orderBefore(std::move(orderBefore)),
        orderAfter(std::move(orderAfter)),
        strokeAction(std::move(strokeAction)),
        shapeAction(std::move(shapeAction)) {
    this->page = page;
}

void MixedEraseUndoAction::restoreOrder(Control* control, const std::vector<const Element*>& order) {
    std::unordered_map<const Element*, size_t> rank;
    rank.reserve(order.size());
    for (size_t i = 0; i < order.size(); ++i) {
        rank.emplace(order[i], i);
    }
    {
        std::unique_lock<Document> lock(*control->getDocument());
        auto& elements = layer->getElements();
        std::stable_sort(elements.begin(), elements.end(), [&](const ElementPtr& a, const ElementPtr& b) {
            auto ia = rank.find(a.get());
            auto ib = rank.find(b.get());
            size_t ra = ia == rank.end() ? order.size() : ia->second;
            size_t rb = ib == rank.end() ? order.size() : ib->second;
            return ra < rb;
        });
    }
    this->page->firePageChanged();
}

auto MixedEraseUndoAction::undo(Control* control) -> bool {
    // Reverse of the order of the gesture: the shape deletions may have come at any time, so the final order is
    // restored explicitly
    bool ok = shapeAction->undo(control);
    ok = strokeAction->undo(control) && ok;
    restoreOrder(control, orderBefore);
    this->undone = true;
    return ok;
}

auto MixedEraseUndoAction::redo(Control* control) -> bool {
    bool ok = strokeAction->redo(control);
    ok = shapeAction->redo(control) && ok;
    restoreOrder(control, orderAfter);
    this->undone = false;
    return ok;
}

auto MixedEraseUndoAction::getText() -> std::string { return strokeAction->getText(); }
