/*
 * Xournal++
 *
 * Regenerating shape ids for copies of elements
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "Element.h"  // for Element, ElementPtr

namespace xoj::shape {

/**
 * Gives every Shape in `elements` a new id. Call it on every copy of elements that lives next to its original
 * (clipboard paste, page or layer duplication, copied selection): ids must stay unique in a document. This is the
 * single place ids are regenerated.
 */
void assignFreshIds(const std::vector<Element*>& elements);
void assignFreshIds(const std::vector<ElementPtr>& elements);

}  // namespace xoj::shape
