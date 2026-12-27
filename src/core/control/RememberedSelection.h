/*
 * Xournal++
 *
 * The selection, over a change of the document which puts other objects in the place of its elements
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <unordered_set>  // for unordered_set

#include "model/Ids.h"      // for ElementId, LayerId
#include "model/PageRef.h"  // for PageRef

class Control;

class RememberedSelection {
public:
    /// The selection as it is now, if there is one. It does not end it
    explicit RememberedSelection(Control& control);

    /// Selects those of its elements which are still on the layer, if that is in use. Their frame is computed anew
    void restore() const;

private:
    Control* control;
    LayerId layer = LayerId::NONE;  ///< NONE: there was no selection
    PageRef page;
    /// By id: another object may have taken the place of one, with the same id
    std::unordered_set<ElementId> elements;
};
