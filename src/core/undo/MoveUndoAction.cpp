#include "MoveUndoAction.h"

#include <mutex>    // for lock_guard
#include <utility>  // for move

#include "control/Control.h"  // for Control
#include "model/Document.h"   // for Document
#include "model/Element.h"    // for Element
#include "model/XojPage.h"    // for XojPage
#include "util/i18n.h"        // for _

MoveUndoAction::MoveUndoAction(const PageRef& page, std::vector<Element*> elements, double dx, double dy):
        UndoAction("MoveUndoAction"), elements(std::move(elements)), dx(dx), dy(dy) {
    this->page = page;
}

void MoveUndoAction::move(Control* control, double x, double y) {
    {
        std::lock_guard lock(*control->getDocument());
        for (Element* e: this->elements) {
            e->move(x, y);
        }
    }
    if (!this->elements.empty()) {
        this->page->firePageChanged();
    }
}

auto MoveUndoAction::undo(Control* control) -> bool {
    move(control, -this->dx, -this->dy);
    this->undone = true;
    return true;
}

auto MoveUndoAction::redo(Control* control) -> bool {
    move(control, this->dx, this->dy);
    this->undone = false;
    return true;
}

auto MoveUndoAction::getText() -> std::string { return _("Move"); }
