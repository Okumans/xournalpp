/*
 * Xournal++
 *
 * Something which keeps elements of the document off their layer for a while
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include "Element.h"                   // for ElementPtr
#include "ElementInsertionPosition.h"  // for InsertionOrder

class Layer;

/**
 * Something with a part of the document that is not on its layer: a gesture which took elements off and will give them
 * back or which changes them already, or an editor whose text is not written back yet. The document asks it when it is
 * written meanwhile (Document::getElementsToSave).
 *
 * A crash handler asks too, in whatever state the program is. An answer must not take the document's lock, wait
 * indefinitely for a lock which may never be released, or call GTK or Pango: it copies what has been prepared before.
 */
class ElementHolder {
public:
    /**
     * @return copies of the elements which belong on `layer`, as they are to be written, each with the depth it takes
     * there (Element::InvalidIndex: on top).
     */
    virtual InsertionOrder copyHeldElements(const Layer* layer) const = 0;

    struct Replacement {
        const Element* element;  ///< It is on the layer, but out of date
        ElementPtr copy;         ///< What is to be written in its place. nullptr: leave it out
    };
    /// @return what is to be written instead of elements which are on `layer`
    virtual std::vector<Replacement> copyReplacements([[maybe_unused]] const Layer* layer) const { return {}; }

protected:
    ~ElementHolder() = default;
};
