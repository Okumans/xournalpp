/*
 * Xournal++
 *
 * Whoever keeps pointers to elements of a layer without owning them
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <span>  // for span

class Element;
class Layer;

/**
 * Told by the layer itself, whatever takes the elements off it: the list of elements can only be changed by Layer.
 *
 * Registered with Layer::addWatcher(). The functions are called while the document is locked: they may not lock it.
 */
class ElementWatcher {
public:
    /// These elements are about to leave the layer. They still are on it.
    virtual void elementsLeave(std::span<const Element* const> elements) = 0;
    /// The layer is about to be deleted or taken off its page. It has forgotten the watcher already.
    virtual void layerGoes() = 0;

protected:
    ~ElementWatcher() = default;
};
