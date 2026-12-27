#include "TextStyleUndoAction.h"

#include <utility>  // for move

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

bool TextStyleUndoAction::apply(bool useAfter) {
    Range r;
    for (auto& e: entries) {
        r = r.unite(Range(e.text->getBoundingBox()));
        (useAfter ? e.after : e.before).applyTo(*e.text);
        r = r.unite(Range(e.text->getBoundingBox()));
    }
    this->changed = r;
    return true;
}

auto TextStyleUndoAction::takeBack(const DocumentWrite&) -> bool { return apply(false); }

auto TextStyleUndoAction::repeat(const DocumentWrite&) -> bool { return apply(true); }

void TextStyleUndoAction::tell(Control*) {
    if (!this->entries.empty()) {
        this->page->fireRangeChanged(this->changed);
    }
}

std::string TextStyleUndoAction::getText() { return _("Change text formatting"); }
