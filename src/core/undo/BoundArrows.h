/*
 * Xournal++
 *
 * Arrows which are bound to an element follow it after each change
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <utility>   // for pair
#include <vector>    // for vector

#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/PageRef.h"        // for PageRef
#include "model/ShapeBinding.h"   // for OldPoints
#include "util/Range.h"           // for Range

class Document;
class Element;

namespace xoj::undo {

/// The pages on which an arrow has moved, with its old and new place
using MovedArrows = std::vector<std::pair<PageRef, Range>>;

/// Leads the bound arrows on these pages to their elements. Pages which are not in the document are left alone
/// @param old if given, the arrows which have moved are noted here with the points they had
MovedArrows rerouteBoundArrows(const DocumentWrite& write, const std::vector<PageRef>& pages,
                               xoj::shape::OldPoints* old = nullptr);

/// Tells the listeners of the pages, when the document is not locked any more
void tell(MovedArrows moved);

/// Whether an arrow may move if this element comes, goes or changes: it is one, or one may be bound to it
bool concernsBoundArrows(const Element& element);

/**
 * The lock for a change inside of elements, which the EditRecorder does not make: a color, a place. When it ends, the
 * arrows bound to them follow before anybody else sees the document. Then the listeners are told of the arrows.
 */
class ChangeInPlace {
public:
    ChangeInPlace(Document& doc, PageRef page);
    ~ChangeInPlace();
    ChangeInPlace(const ChangeInPlace&) = delete;
    ChangeInPlace& operator=(const ChangeInPlace&) = delete;

private:
    std::optional<DocumentWrite> write;
    PageRef page;
};

}  // namespace xoj::undo
