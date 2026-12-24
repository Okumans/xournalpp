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

#include "ElementInsertionPosition.h"  // for InsertionOrder

class Layer;

/**
 * A selection or a gesture which took elements off a layer and will give them back. The document asks it when it is
 * written meanwhile (Document::getElementsToSave).
 */
class ElementHolder {
public:
    /**
     * @return copies of the elements which belong on `layer`, as they are to be written, each with the depth it takes
     * there (Element::InvalidIndex: on top). Must not take the document's lock: a crash handler asks too.
     */
    virtual InsertionOrder copyHeldElements(const Layer* layer) const = 0;

protected:
    ~ElementHolder() = default;
};
