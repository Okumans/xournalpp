#include "ShapeIds.h"

#include <array>          // for array
#include <cstddef>        // for size_t
#include <unordered_map>  // for unordered_map

#include "Shape.h"       // for Shape
#include "ShapeTypes.h"  // for newShapeId

namespace xoj::shape {

void remapIds(const std::vector<Element*>& batch) {
    // Old id of every bindable element (closed shape, Text, TexImage, Image) of the batch, to its new id
    std::unordered_map<ShapeId, ShapeId> renamed;
    std::vector<Shape*> shapes;
    for (Element* e: batch) {
        if (!e) {
            continue;
        }
        if (e->getType() == ELEMENT_SHAPE) {
            shapes.push_back(static_cast<Shape*>(e));
        } else if (const ShapeId oldId = e->getBindingId(); oldId != 0) {
            const ShapeId fresh = newShapeId();
            renamed.emplace(oldId, fresh);
            e->setBindingId(fresh);
        }
    }
    for (Shape* s: shapes) {
        const ShapeId fresh = newShapeId();
        if (s->isClosed() && s->getId() != 0) {
            renamed.emplace(s->getId(), fresh);
        }
        s->setId(fresh);
    }
    for (Shape* s: shapes) {
        if (s->isClosed()) {
            continue;
        }
        std::array<ShapeBinding, 2> mapped;
        for (const ShapeEnd end: {ShapeEnd::Start, ShapeEnd::End}) {
            const auto it = renamed.find(s->getBinding(end).target);
            if (it != renamed.end()) {
                // The anchor is relative to the target: it holds for the copy of it too
                mapped[static_cast<size_t>(end)] = {it->second, s->getBinding(end).anchor};
            }
        }
        if (s->getPoints().size() < 3 && mapped[1].target == mapped[0].target) {
            mapped[1] = {};  // Never both ends of a 2-point shape on one target
        }
        // Both ends first unbound, so that the new targets can not clash on the way
        s->setBinding(ShapeEnd::Start, {});
        s->setBinding(ShapeEnd::End, {});
        s->setBinding(ShapeEnd::Start, mapped[0]);
        s->setBinding(ShapeEnd::End, mapped[1]);
    }
}

void remapIds(const std::vector<ElementPtr>& batch) {
    std::vector<Element*> raw;
    raw.reserve(batch.size());
    for (const ElementPtr& e: batch) {
        raw.push_back(e.get());
    }
    remapIds(raw);
}

}  // namespace xoj::shape
