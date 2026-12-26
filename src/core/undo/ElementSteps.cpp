#include "ElementSteps.h"

#include <algorithm>  // for any_of
#include <utility>    // for move

#include "control/Control.h"  // for Control
#include "util/i18n.h"        // for _

#include "EditRecorder.h"     // for EditRecorder
#include "UndoRedoHandler.h"  // for UndoRedoHandler

namespace xoj::undo {

auto insertText(const Element& element) -> std::string {
    switch (element.getType()) {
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
    }
    return "";
}

static auto nameOf(const std::vector<const Element*>& elements) -> std::string {
    const auto type = elements.front()->getType();
    if (std::any_of(elements.begin(), elements.end(), [type](const Element* e) { return e->getType() != type; })) {
        return _("elements");
    }
    switch (type) {
        case ELEMENT_STROKE:
            return _("stroke");
        case ELEMENT_IMAGE:
            return _("image");
        case ELEMENT_TEXIMAGE:
            return _("latex");
        case ELEMENT_TEXT:
            return _("text");
        case ELEMENT_LINK:
            return _("link");
        case ELEMENT_SHAPE:
            return _("shape");
    }
    return "";
}

auto pasteText(const std::vector<const Element*>& elements) -> std::string {
    return elements.empty() ? _("Paste") : std::string(_("Paste")) + " " + nameOf(elements);
}

auto deleteText(const std::vector<const Element*>& elements) -> std::string {
    return elements.empty() ? _("Delete") : std::string(_("Delete")) + " " + nameOf(elements);
}

auto insertAsStep(Control& control, const PageRef& page, Layer& layer, ElementPtr element) -> Element* {
    std::string text = insertText(*element);
    EditRecorder edit(*control.getDocument());
    Element* raw = edit.insert(page, layer, std::move(element));
    control.getUndoRedoHandler()->addUndoAction(edit.finish(std::move(text)));
    return raw;
}

}  // namespace xoj::undo
