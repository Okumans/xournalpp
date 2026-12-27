#include "ColorUndoAction.h"

#include <algorithm>  // for max, min
#include <memory>     // for __shared_ptr_access, __shared_ptr_acces...
#include <optional>   // for optional
#include <utility>    // for move
#include <vector>     // for vector

#include "model/Element.h"    // for Element
#include "model/Text.h"       // for Text, Text::StyleRun
#include "model/XojPage.h"    // for XojPage
#include "undo/UndoAction.h"  // for UndoAction
#include "util/Rectangle.h"   // for Rectangle
#include "util/i18n.h"        // for _

using xoj::util::Rectangle;

class ColorUndoActionEntry {
public:
    ColorUndoActionEntry(Element* e, Color oldColor, Color newColor): e(e), oldColor(oldColor), newColor(newColor) {
        if (const auto* text = dynamic_cast<const Text*>(e)) {
            this->oldStyleRuns = text->getStyleRuns();
        }
    }
    Element* e;
    Color oldColor;
    Color newColor;
    std::optional<std::vector<Text::StyleRun>> oldStyleRuns;
    std::optional<std::vector<Text::StyleRun>> newStyleRuns;
};

ColorUndoAction::ColorUndoAction(const PageRef& page, Layer* layer): UndoAction("ColorUndoAction") {
    this->page = page;
    this->layer = layer;
}

ColorUndoAction::~ColorUndoAction() {
    for (ColorUndoActionEntry* e: this->data) {
        delete e;
    }
}

void ColorUndoAction::addStroke(Element* e, Color originalColor, Color newColor) {
    this->data.push_back(new ColorUndoActionEntry(e, originalColor, newColor));
}

auto ColorUndoAction::takeBack(const DocumentWrite&) -> bool {
    Range range;
    for (ColorUndoActionEntry* e: this->data) {
        auto* text = dynamic_cast<Text*>(e->e);
        if (text && !e->newStyleRuns) {
            e->newStyleRuns = text->getStyleRuns();
        }
        e->e->setColor(e->oldColor);
        if (text && e->oldStyleRuns) {
            text->setStyleRuns(*e->oldStyleRuns);
        }
        range = range.unite(Range(e->e->getBoundingBox()));
    }
    this->changed = range;
    return true;
}

auto ColorUndoAction::repeat(const DocumentWrite&) -> bool {
    Range range;
    for (ColorUndoActionEntry* e: this->data) {
        e->e->setColor(e->newColor);
        if (auto* text = dynamic_cast<Text*>(e->e); text && e->newStyleRuns) {
            text->setStyleRuns(*e->newStyleRuns);
        }
        range = range.unite(Range(e->e->getBoundingBox()));
    }
    this->changed = range;
    return true;
}

void ColorUndoAction::tell(Control*) {
    if (!this->data.empty()) {
        xoj_assert(!this->changed.empty());
        this->page->fireRangeChanged(this->changed);
    }
}

auto ColorUndoAction::getText() -> std::string { return _("Change color"); }
