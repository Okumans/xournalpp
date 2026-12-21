#include "TextStyleUndoAction.h"

#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"
#include "model/Document.h"
#include "model/XojPage.h"
#include "util/Range.h"
#include "util/i18n.h"  // for _

TextStyleUndoAction::Look TextStyleUndoAction::Look::of(const Text& text) {
    return Look{text.getFont(), text.getColor(), text.getStyleRuns(), text.getAlign(), text.getJustify()};
}

void TextStyleUndoAction::Look::applyTo(Text& text) const {
    text.setFont(font);
    text.setColor(color);
    // Also invalidates the size of the box
    text.setStyleRuns(runs);
    text.setAlignment(align);
    text.setJustify(justify);
}

TextStyleUndoAction::TextStyleUndoAction(const PageRef& page, Layer* layer):
        UndoAction("TextStyleUndoAction"), layer(layer) {
    this->page = page;
}

void TextStyleUndoAction::add(Text* text, Look before, Look after) {
    entries.push_back(Entry{text, std::move(before), std::move(after)});
}

bool TextStyleUndoAction::apply(Control* control, bool useAfter) {
    if (entries.empty()) {
        return true;
    }
    Range r;
    {
        std::unique_lock<Document> lock(*control->getDocument());
        for (auto& e: entries) {
            r = r.unite(Range(e.text->getBoundingBox()));
            (useAfter ? e.after : e.before).applyTo(*e.text);
            r = r.unite(Range(e.text->getBoundingBox()));
        }
    }
    this->page->fireRangeChanged(r);
    this->undone = !useAfter;
    return true;
}

bool TextStyleUndoAction::undo(Control* control) { return apply(control, false); }

bool TextStyleUndoAction::redo(Control* control) { return apply(control, true); }

std::string TextStyleUndoAction::getText() { return _("Change text formatting"); }
