#include "UndoAction.h"

#include <utility>  // for move

#include "control/Control.h"      // for Control
#include "model/DocumentWrite.h"  // for DocumentWrite

#include "BoundArrows.h"  // for rerouteBoundArrows

UndoAction::UndoAction(std::string className): className(std::move(className)) {}

auto UndoAction::undo(Control* control) -> bool { return undo(*control->getDocument(), control); }

auto UndoAction::undo(Document& doc, Control* control) -> bool { return run(&UndoAction::takeBack, doc, control); }

auto UndoAction::redo(Control* control) -> bool { return redo(*control->getDocument(), control); }

auto UndoAction::redo(Document& doc, Control* control) -> bool { return run(&UndoAction::repeat, doc, control); }

auto UndoAction::run(bool (UndoAction::*change)(const DocumentWrite&), Document& doc, Control* control) -> bool {
    prepare(control);
    bool done = false;
    xoj::undo::MovedArrows moved;
    {
        const DocumentWrite write(doc);
        done = (this->*change)(write);
        moved = xoj::undo::rerouteBoundArrows(write, getPages());
    }
    tell(control);
    xoj::undo::tell(std::move(moved));
    return done;
}

auto UndoAction::getPages() -> std::vector<PageRef> {
    std::vector<PageRef> pages;
    pages.push_back(this->page);
    return pages;
}

auto UndoAction::getClassName() const -> std::string const& { return this->className; }
