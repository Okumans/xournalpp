#include "BoundArrows.h"

#include "model/Document.h"       // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/Element.h"        // for Element
#include "model/Layer.h"          // for Layer
#include "model/Shape.h"          // for Shape
#include "model/ShapeBinding.h"   // for rerouteBindings
#include "model/XojPage.h"        // for XojPage
#include "util/Util.h"            // for npos

namespace xoj::undo {

auto rerouteBoundArrows(const DocumentWrite& write, const std::vector<PageRef>& pages, xoj::shape::OldPoints* old)
        -> MovedArrows {
    MovedArrows moved;
    for (const PageRef& page: pages) {
        if (!page || write.getDocument().indexOf(page) == npos) {
            continue;
        }
        Range changed;
        for (Layer* layer: page->getLayers()) {
            changed = changed.unite(xoj::shape::rerouteBindings(*layer, old));
        }
        if (changed.isValid()) {
            moved.emplace_back(page, changed);
        }
    }
    return moved;
}

void tell(MovedArrows moved) {
    for (auto& [page, range]: moved) {
        page->fireRangeChanged(range);
    }
}

bool concernsBoundArrows(const Element& element) {
    if (element.getBindingId() != 0) {
        return true;
    }
    if (element.getType() != ELEMENT_SHAPE) {
        return false;
    }
    const auto& shape = static_cast<const Shape&>(element);
    return shape.getBinding(ShapeEnd::Start).target != 0 || shape.getBinding(ShapeEnd::End).target != 0;
}

ChangeInPlace::ChangeInPlace(Document& doc, PageRef page): write(std::in_place, doc), page(std::move(page)) {}

ChangeInPlace::~ChangeInPlace() {
    auto moved = rerouteBoundArrows(*this->write, {this->page});
    this->write.reset();
    tell(std::move(moved));
}

}  // namespace xoj::undo
