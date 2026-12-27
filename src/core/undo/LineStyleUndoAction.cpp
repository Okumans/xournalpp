#include "LineStyleUndoAction.h"

#include <algorithm>  // for max, min
#include <memory>     // for __shared_ptr_access, __shared_ptr_acces...

#include "model/PageRef.h"    // for PageRef
#include "model/Stroke.h"     // for Stroke
#include "model/XojPage.h"    // for XojPage
#include "undo/UndoAction.h"  // for UndoAction
#include "util/Rectangle.h"   // for Rectangle
#include "util/i18n.h"        // for _

using xoj::util::Rectangle;

LineStyleUndoAction::LineStyleUndoAction(const PageRef& page, Layer* layer): UndoAction("LineStyleUndoAction") {
    this->page = page;
    this->layer = layer;
}

void LineStyleUndoAction::addStroke(Stroke* s, LineStyle originalStyle, LineStyle newStyle) {
    this->data.emplace_back(s, originalStyle, newStyle);
}

auto LineStyleUndoAction::takeBack(const DocumentWrite&) -> bool {
    Range r;
    for (LineStyleUndoActionEntry& e: this->data) {
        e.s->setLineStyle(e.oldStyle);
        r = r.unite(Range(e.s->getBoundingBox()));
    }
    this->changed = r;
    return true;
}

auto LineStyleUndoAction::repeat(const DocumentWrite&) -> bool {
    Range r;
    for (LineStyleUndoActionEntry& e: this->data) {
        e.s->setLineStyle(e.newStyle);
        r = r.unite(Range(e.s->getBoundingBox()));
    }
    this->changed = r;
    return true;
}

void LineStyleUndoAction::tell(Control*) {
    if (!this->data.empty()) {
        xoj_assert(!this->changed.empty());
        this->page->fireRangeChanged(this->changed);
    }
}

auto LineStyleUndoAction::getText() -> std::string { return _("Change line style"); }
