#include "ShapeIds.h"

#include "Shape.h"       // for Shape
#include "ShapeTypes.h"  // for newShapeId

namespace xoj::shape {

void assignFreshIds(const std::vector<Element*>& elements) {
    for (Element* e: elements) {
        if (e && e->getType() == ELEMENT_SHAPE) {
            static_cast<Shape*>(e)->setId(newShapeId());
        }
    }
}

void assignFreshIds(const std::vector<ElementPtr>& elements) {
    for (const ElementPtr& e: elements) {
        if (e && e->getType() == ELEMENT_SHAPE) {
            static_cast<Shape*>(e.get())->setId(newShapeId());
        }
    }
}

}  // namespace xoj::shape
