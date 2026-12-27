#include "MoveUndoAction.h"

#include <utility>  // for move

#include "model/Element.h"    // for Element
#include "model/XojPage.h"    // for XojPage
#include "util/i18n.h"        // for _

MoveUndoAction::MoveUndoAction(const PageRef& page, std::vector<Element*> elements, double dx, double dy):
        UndoAction("MoveUndoAction"), elements(std::move(elements)), dx(dx), dy(dy) {
    this->page = page;
}

void MoveUndoAction::move(double x, double y) {
    for (Element* e: this->elements) {
        e->move(x, y);
    }
}

auto MoveUndoAction::takeBack(const DocumentWrite&) -> bool {
    move(-this->dx, -this->dy);
    return true;
}

auto MoveUndoAction::repeat(const DocumentWrite&) -> bool {
    move(this->dx, this->dy);
    return true;
}

void MoveUndoAction::tell(Control*) {
    if (!this->elements.empty()) {
        this->page->firePageChanged();
    }
}

auto MoveUndoAction::getText() -> std::string { return _("Move"); }
