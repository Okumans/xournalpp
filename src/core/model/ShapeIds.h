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
 * Gives every Shape and Text in `batch` a new id, and remaps the bindings among them. Call it once on the whole batch
 * of a copy of elements that lives next to its original (clipboard paste, Ctrl-drag duplicate, page or layer
 * duplication): ids must stay unique in a document, and the copies must be bound to each other, not to the originals.
 *  - A binding to a closed shape or Text of the batch follows that element's new id.
 *  - A binding to anything else (an element outside the batch, a shape that is not closed) is dropped, so a copied
 *    arrow never ends up bound to the original of its target.
 * This is the single place ids are regenerated.
 */
void remapIds(const std::vector<Element*>& batch);
void remapIds(const std::vector<ElementPtr>& batch);

}  // namespace xoj::shape
