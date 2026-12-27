/*
 * Xournal++
 *
 * Undo action for the links of elements
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/LinkTarget.h"  // for LinkTargetPtr
#include "model/PageRef.h"     // for PageRef
#include "util/Range.h"        // for Range

#include "UndoAction.h"  // for UndoAction

class Control;
class DocumentWrite;
class Element;

class LinkUndoAction: public UndoAction {
public:
    explicit LinkUndoAction(const PageRef& page);

    bool takeBack(const DocumentWrite& write) override;
    bool repeat(const DocumentWrite& write) override;
    void tell(Control* control) override;
    std::string getText() override;

    void add(Element* element, LinkTargetPtr before, LinkTargetPtr after);
    bool empty() const { return entries.empty(); }

private:
    struct Entry {
        Element* element;
        LinkTargetPtr before;
        LinkTargetPtr after;
    };
    bool apply(bool useAfter);

    std::vector<Entry> entries;
    Range changed;  ///< by the last takeBack() or repeat()
};
