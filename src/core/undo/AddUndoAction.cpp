#include "AddUndoAction.h"

#include <memory>  // for __shared_ptr_access, __shared_pt...
#include <mutex>   // for unique_lock

#include <glib.h>  // for g_warning

#include "control/Control.h"
#include "model/Document.h"
#include "model/Element.h"    // for Element, ELEMENT_IMAGE, ELEMENT_...
#include "model/Layer.h"      // for Layer
#include "model/XojPage.h"    // for XojPage
#include "undo/UndoAction.h"  // for UndoAction
#include "util/i18n.h"        // for _

AddUndoAction::AddUndoAction(const PageRef& page, Layer* layer, bool eraser):
        UndoAction("AddUndoAction"), layer(layer) {
    this->page = page;
    this->eraser = eraser;
}

void AddUndoAction::addElement(Element* e) { elements.emplace_back(e); }

auto AddUndoAction::redo(Control* control) -> bool {
    if (elements.empty()) {
        g_warning("Could not undo AddUndoAction, there is nothing to undo");

        this->undone = true;
        return false;
    }

    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->layer->insertElements(std::move(this->removed));
    }
    for (const auto& elem: elements) {
        this->page->fireElementChanged(elem.e);
    }

    this->undone = true;
    return true;
}

auto AddUndoAction::undo(Control* control) -> bool {
    if (elements.empty()) {
        g_warning("Could not redo AddUndoAction, there is nothing to redo");

        this->undone = false;
        return false;
    }

    Document* doc = control->getDocument();
    {
        std::unique_lock<Document> lock(*doc);
        this->removed = this->layer->removeElementsAt(this->elements);
        this->elements = refInsertionOrder(this->removed);
    }
    for (const auto& elem: elements) {
        this->page->fireElementChanged(elem.e);
    }
    this->undone = false;

    return true;
}

auto AddUndoAction::getText() -> std::string {
    std::string text;

    if (eraser) {
        text = _("Erase stroke");
    } else {
        text = _("Paste");

        if (!elements.empty()) {
            ElementType type = elements.front().e->getType();

            for (auto elemIter = ++elements.begin(); elemIter != elements.end(); ++elemIter) {
                if (type != elemIter->e->getType()) {
                    text += " ";
                    text += _("elements");
                    return text;
                }
            }

            text += " ";
            switch (type) {
                case ELEMENT_STROKE:
                    text += _("stroke");
                    break;
                case ELEMENT_IMAGE:
                    text += _("image");
                    break;
                case ELEMENT_TEXIMAGE:
                    text += _("latex");
                    break;
                case ELEMENT_TEXT:
                    text += _("text");
                    break;
                case ELEMENT_LINK:
                    text += _("link");
                    break;
                case ELEMENT_SHAPE:
                    text += _("shape");
                    break;
            }
        }
    }
    return text;
}
