/*
 * Xournal++
 *
 * How the kinds of elements are drawn: a table beside the one of the kinds (model/kinds/ElementKind.h), by the same
 * type of the element. The model does not know the view, so a kind cannot hold this itself; a new kind registers both.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr

#include "model/Element.h"      // for Element, ElementType
#include "util/Registration.h"  // for Registration

namespace xoj::view {

class Context;
class HoverHighlight;

/// One instance for each kind, which lives as long as the program. Any thread may ask it.
class ElementPainter {
public:
    ElementPainter() = default;
    ElementPainter(const ElementPainter&) = delete;
    ElementPainter& operator=(const ElementPainter&) = delete;
    virtual ~ElementPainter() = default;

    /// Draws the element in page coordinates. Wherever elements are drawn, it is by this: page, export, preview
    virtual void draw(const Element& e, const Context& ctx) const = 0;
    /// What shows that the pointer is over it, or null for nothing to see. Default: its box
    virtual std::unique_ptr<HoverHighlight> hoverHighlight(const Element& e) const;
    /// Whether a selection which is resized shows it drawn anew, as its lines, heads or words must not be stretched
    /// with the picture. Default: no
    virtual bool drawnAnewWhenResized(const Element&) const { return false; }
};

/// Adds the painter of a type. It must have none yet. Only on the UI thread, before there is an element of the type
[[nodiscard]] xoj::util::Registration registerPainter(ElementType type, const ElementPainter& painter);
/// Null if the type has none
const ElementPainter* findPainter(const Element& e);

}  // namespace xoj::view
