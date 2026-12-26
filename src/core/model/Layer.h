/*
 * Xournal++
 *
 * A layer on a page
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <span>      // for span
#include <string>    // for string
#include <vector>    // for vector

#include "util/PointerContainerView.h"

#include "Element.h"                   // for Element, Element::Index
#include "ElementInsertionPosition.h"  // for InsertionOrder
#include "Extras.h"                    // for Extras

class ElementWatcher;

template <class T>
using optional = std::optional<T>;

class Layer {
public:
    Layer();
    virtual ~Layer();

    using Index = size_t;

public:
    /**
     * Appends an Element to this Layer
     *
     * @note Performs a check to determine whether the element is already contained in the Layer
     */
    void addElement(ElementPtr e);

    /**
     * Inserts an Element in the specified position of the Layer%s internal list
     *
     * @note Performs a check to determine whether the element is already contained in the Layer
     */
    void insertElement(ElementPtr e, Element::Index pos);

    /**
     * Returns the index of the given Element with respect to the internal list
     */
    auto indexOf(const Element* e) const -> Element::Index;

    /**
     * Removes an Element from the Layer and optionally deletes it
     * @return the position the element occupied
     */
    auto removeElement(const Element* e) -> InsertionPosition;

    /**
     * Removes the Element. If e is not at index pos, tries to find it elsewhere (this could happen is the layer was
     * modified between now and when pos was computed)
     * @return The actual position of the removed element
     */
    auto removeElementAt(const Element* e, Element::Index pos) -> InsertionPosition;

    /**
     * Removes the Elements. If an element cannot be found at its designated position, it is search through the layer
     */
    auto removeElementsAt(InsertionOrderRef const& elts) -> InsertionOrder;

    /**
     * Inserts each element at its position, all in one pass. This puts back what removeElementsAt() took out: the
     * positions are those in the resulting list. An element whose position is past the end goes on top.
     */
    void insertElements(InsertionOrder elts);

    /**
     * Puts `replacement` where `old` is, at the same depth, and returns `old`. If `old` is not on the layer,
     * `replacement` goes on top and nullptr is returned.
     */
    auto replaceElement(const Element* old, ElementPtr replacement) -> ElementPtr;

    /**
     * Moves elements of this layer to `target`, each to the position given with it.
     * @return the elements with the positions they had here: moveElementsTo() on `target` brings them back exactly
     */
    auto moveElementsTo(Layer& target, const InsertionOrderRef& places) -> InsertionOrderRef;

    /**
     * Removes all Elements from the Layer *without freeing them*. Returns the elements.
     */
    auto clearNoFree() -> std::vector<ElementPtr>;

    /**
     * Returns an iteratable over the Element%s contained in this Layer. The elements may be changed, the list only by
     * the functions above: they tell the watchers.
     */
    auto getElements() -> const std::vector<ElementPtr>&;

    auto getElementsView() const -> xoj::util::PointerContainerView<std::vector<ElementPtr>>;

    /// `watcher` is told before an element leaves the layer, until removeWatcher(). See ElementWatcher
    void addWatcher(ElementWatcher* watcher);
    void removeWatcher(ElementWatcher* watcher);
    /// Tells the watchers that this layer goes, and forgets them. Called when it is taken off its page
    void dismissWatchers();

    /**
     * Returns whether or not the Layer is empty
     */
    auto isAnnotated() const -> bool;

    /**
     * @return true if the layer is visible
     */
    auto isVisible() const -> bool;

    /**
     * @param visible true if the layer is visible
     */
    void setVisible(bool visible);

    /**
     * Creates a deep copy of this Layer by copying all of the Element%s contained in it
     */
    auto clone() const -> Layer*;

    /**
     * @return true if layer has a name
     */
    auto hasName() const -> bool;

    /**
     * @return layer custom name or empty string if custom name is not set
     */
    auto getName() const -> std::string;

    /**
     * Sets custom name for the layer
     */
    void setName(const std::string& newName);
    /// Back to having no name of its own
    void resetName();

    /// See xoj::Extras
    const xoj::Extras& getExtras() const { return extras; }
    void setExtras(xoj::Extras value) { extras = std::move(value); }

private:
    void tellLeaving(std::span<const Element* const> leaving) const;

    std::vector<ElementPtr> elements;
    std::vector<ElementWatcher*> watchers;

    bool visible = true;

    std::optional<std::string> name;

    xoj::Extras extras;
};
