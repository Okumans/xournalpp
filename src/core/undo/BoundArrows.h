/*
 * Xournal++
 *
 * Arrows which are bound to an element follow it after each change
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <utility>  // for pair
#include <vector>   // for vector

#include "model/PageRef.h"  // for PageRef
#include "util/Range.h"     // for Range

class DocumentWrite;

namespace xoj::undo {

/// The pages on which an arrow has moved, with its old and new place
using MovedArrows = std::vector<std::pair<PageRef, Range>>;

/// Leads the bound arrows on these pages to their elements. Pages which are not in the document are left alone
MovedArrows rerouteBoundArrows(const DocumentWrite& write, const std::vector<PageRef>& pages);

/// Tells the listeners of the pages, when the document is not locked any more
void tell(MovedArrows moved);

}  // namespace xoj::undo
