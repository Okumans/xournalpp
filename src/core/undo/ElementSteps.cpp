#include "ElementSteps.h"

#include <algorithm>  // for all_of
#include <utility>    // for move

#include "control/Control.h"          // for Control
#include "model/kinds/ElementKind.h"  // for kindOf
#include "util/i18n.h"                // for _

#include "EditRecorder.h"     // for EditRecorder
#include "UndoRedoHandler.h"  // for UndoRedoHandler

namespace xoj::undo {

using xoj::kinds::ElementKind;
using xoj::kinds::kindOf;
using xoj::kinds::UndoVerb;

auto insertText(const Element& element) -> std::string { return kindOf(element).undoText(UndoVerb::INSERT); }

/// The kind of all these elements, or null if there are several (or no element)
static auto commonKind(const std::vector<const Element*>& elements) -> const ElementKind* {
    const ElementKind* kind = elements.empty() ? nullptr : &kindOf(*elements.front());
    return std::ranges::all_of(elements, [&](const Element* e) { return &kindOf(*e) == kind; }) ? kind : nullptr;
}

auto pasteText(const std::vector<const Element*>& elements) -> std::string {
    const auto* kind = commonKind(elements);
    return kind ? kind->undoText(UndoVerb::PASTE) : elements.empty() ? _("Paste") : _("Paste elements");
}

auto deleteText(const std::vector<const Element*>& elements) -> std::string {
    const auto* kind = commonKind(elements);
    return kind ? kind->undoText(UndoVerb::REMOVE) : elements.empty() ? _("Delete") : _("Delete elements");
}

auto insertAsStep(Control& control, const PageRef& page, Layer& layer, ElementPtr element) -> Element* {
    std::string text = insertText(*element);
    EditRecorder edit(*control.getDocument());
    Element* raw = edit.insert(page, layer, std::move(element));
    control.getUndoRedoHandler()->addUndoAction(edit.finish(std::move(text)));
    return raw;
}

}  // namespace xoj::undo
