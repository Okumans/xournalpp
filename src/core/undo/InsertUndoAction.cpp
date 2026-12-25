#include "InsertUndoAction.h"

#include <memory>   // for allocator, __shared_ptr_access, __share...
#include <mutex>    // for unique_lock
#include <utility>  // for move

#include "control/Control.h"
#include "model/Document.h"
#include "model/Element.h"    // for Element, ELEMENT_IMAGE, ELEMENT_STROKE
#include "model/Layer.h"      // for Layer
#include "model/PageRef.h"    // for PageRef
#include "model/XojPage.h"    // for XojPage
#include "undo/UndoAction.h"  // for UndoAction
#include "util/i18n.h"        // for _

InsertUndoAction::InsertUndoAction(const PageRef& page, Layer* layer, const Element* element):
        UndoAction("InsertUndoAction"), layer(layer), element(element), elementOwn(nullptr) {
    this->page = page;
}

InsertUndoAction::~InsertUndoAction() = default;

auto InsertUndoAction::getText() -> std::string {
    switch (element->getType()) {
        case ELEMENT_STROKE:
            return _("Draw stroke");
        case ELEMENT_TEXT:
            return _("Write text");
        case ELEMENT_IMAGE:
            return _("Insert image");
        case ELEMENT_TEXIMAGE:
            return _("Insert latex");
        case ELEMENT_SHAPE:
            return _("Draw shape");
        case ELEMENT_LINK:
            return _("Insert link");
        default:
            return "";
    }
}

auto InsertUndoAction::undo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        auto [own, pos] = this->layer->removeElement(this->element);
        this->elementOwn = std::move(own);
        this->elementPos = pos;
    }

    this->page->fireElementChanged(this->element);

    this->undone = true;

    return true;
}

auto InsertUndoAction::redo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->layer->insertElement(std::move(this->elementOwn), this->elementPos);
    }

    this->page->fireElementChanged(this->element);

    this->undone = false;

    return true;
}

InsertsUndoAction::InsertsUndoAction(const PageRef& page, Layer* layer, std::vector<const Element*> elements):
        UndoAction("InsertsUndoAction"), layer(layer), elements(std::move(elements)) {
    this->page = page;
}

InsertsUndoAction::~InsertsUndoAction() = default;

auto InsertsUndoAction::getText() -> std::string { return _("Insert elements"); }

auto InsertsUndoAction::undo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        InsertionOrderRef refs;
        refs.reserve(this->elements.size());
        for (const Element* elem: this->elements) {
            refs.emplace_back(elem);
        }
        this->elementsOwn = this->layer->removeElementsAt(refs);
    }
    for (const Element* elem: this->elements) {
        this->page->fireElementChanged(elem);
    }

    this->undone = true;

    return true;
}

auto InsertsUndoAction::redo(Control* control) -> bool {
    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->layer->insertElements(std::move(this->elementsOwn));
    }

    for (auto&& elem: this->elements) {
        this->page->fireElementChanged(elem);
    }

    this->undone = false;

    return true;
}
