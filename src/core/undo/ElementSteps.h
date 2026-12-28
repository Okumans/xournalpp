/*
 * Xournal++
 *
 * The usual undo steps about elements: their names in the menu, and drawing a new element
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <string>  // for string
#include <vector>  // for vector

#include "model/Element.h"  // for Element, ElementPtr
#include "model/PageRef.h"  // for PageRef

class Document;
class UndoRedoHandler;
class Layer;

namespace xoj::undo {

/// "Draw stroke", "Insert image", ...
std::string insertText(const Element& element);
/// "Paste text", or "Paste elements" if they are of different kinds
std::string pasteText(const std::vector<const Element*>& elements);
/// "Delete stroke", ...
std::string deleteText(const std::vector<const Element*>& elements);

/// Puts a new element on top of the layer, as one undo step. The caller redraws. The document must not be locked
Element* insertAsStep(Document& doc, UndoRedoHandler& undoRedo, const PageRef& page, Layer& layer, ElementPtr element);

}  // namespace xoj::undo
