#include "BoundArrows.h"

#include "model/Document.h"       // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/Layer.h"          // for Layer
#include "model/ShapeBinding.h"   // for rerouteBindings
#include "model/XojPage.h"        // for XojPage
#include "util/Util.h"            // for npos

namespace xoj::undo {

auto rerouteBoundArrows(const DocumentWrite& write, const std::vector<PageRef>& pages) -> MovedArrows {
    MovedArrows moved;
    for (const PageRef& page: pages) {
        if (!page || write.getDocument().indexOf(page) == npos) {
            continue;
        }
        Range changed;
        for (Layer* layer: page->getLayers()) {
            changed = changed.unite(xoj::shape::rerouteBindings(*layer));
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

}  // namespace xoj::undo
