/*
 * Xournal++
 *
 * The geometry of an element at one moment
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for shared_ptr

class Element;

/**
 * All that Element::move(), scale(), rotate() and scaleWithPage() change of an element, see
 * Element::rememberGeometry(). It never changes and does not refer to the element: a selection and undo steps share it.
 * Everything else of the element (its color, its text) is not part of it and stays as it is when the geometry is put
 * back.
 */
class ElementGeometry {
public:
    virtual ~ElementGeometry() = default;

    /// Puts the geometry back exactly (rather than by calculating backwards). `e` is the element it was read from, or a
    /// copy of it.
    virtual void restore(Element& e) const = 0;

    /// Whether `e`, the element it was read from or a copy of it, still has this geometry. Cheap: a stroke whose points
    /// were set again counts as changed, even if they are the same.
    virtual bool isOf(const Element& e) const = 0;
};

using ElementGeometryPtr = std::shared_ptr<const ElementGeometry>;
