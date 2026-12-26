/*
 * Xournal++
 *
 * Undo action for whatever changes the geometry of elements in a way that cannot be calculated backwards exactly, such
 * as scaling or turning a selection: it swaps the geometry before and after
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/ElementGeometry.h"  // for ElementGeometryPtr
#include "model/PageRef.h"          // for PageRef

#include "UndoAction.h"  // for UndoAction

class Control;
class Element;

class GeometryUndoAction: public UndoAction {
public:
    /// `text` is what the undo menu shows
    GeometryUndoAction(const PageRef& page, std::string text);
    ~GeometryUndoAction() override = default;

    /// The element must already have the geometry `after`, and outlive the action
    void add(Element* e, ElementGeometryPtr before, ElementGeometryPtr after);

    bool undo(Control* control) override;
    bool redo(Control* control) override;
    std::string getText() override;

private:
    struct Entry {
        Element* element;
        ElementGeometryPtr before;
        ElementGeometryPtr after;
    };
    void restore(Control* control, ElementGeometryPtr Entry::* geometry);

    std::vector<Entry> entries;
    std::string text;
};
