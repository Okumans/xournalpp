/*
 * Xournal++
 *
 * Makes changes to the layers of pages and writes the undo step for them itself
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>
#include <span>
#include <string>
#include <vector>

#include "model/Element.h"  // for Element, Element::Index, ElementPtr
#include "model/PageRef.h"  // for PageRef

#include "UndoAction.h"  // for UndoActionPtr

class Control;
class Document;
class Layer;

/**
 * Whoever changes what is on a layer asks the recorder. It notes each operation as it happens, with the positions of
 * that moment, so undoing them in reverse order is exact. The elements it takes off stay alive, and undo puts the
 * very same objects back: older undo steps may point at them.
 *
 * A recorder may live as long as a gesture; the document is locked only inside its functions, so the caller must not
 * hold the lock. It tells no page listener about what it does: the caller redraws as it sees fit. Undo, redo and
 * rollback() do tell them.
 */
class EditRecorder {
public:
    /// Puts an element on top of everything else
    static constexpr Element::Index ON_TOP = std::numeric_limits<Element::Index>::max();

    /// One element taken off a layer, and what takes its place at the same depth (nothing to remove it)
    struct Replacement {
        const Element* old;
        std::vector<ElementPtr> by;
    };

    explicit EditRecorder(Document& doc);
    ~EditRecorder();
    EditRecorder(EditRecorder&&) noexcept;
    EditRecorder& operator=(EditRecorder&&) noexcept;

    Element* insert(const PageRef& page, Layer& layer, ElementPtr element, Element::Index pos = ON_TOP);
    /// Many at once: one pass over the layer. Elements which are not on it are left out
    void remove(const PageRef& page, Layer& layer, std::span<const Element* const> elements);
    /// Many at once, as remove()
    void replace(const PageRef& page, Layer& layer, std::vector<Replacement> replacements);
    /// @param order all elements of the layer, bottom to top
    void reorder(const PageRef& page, Layer& layer, const std::vector<const Element*>& order);
    /// Undo and redo redraw this page as a whole, besides telling about the elements
    void changesWholePage(const PageRef& page);

    /// Takes all of it back, as for a cancelled gesture
    void rollback();
    /**
     * One undo step for all of it, and the recorder is empty again. nullptr if no change was asked for. A step is
     * also made if what was to be taken off had already left its layer: the user did something which undo answers to
     */
    [[nodiscard]] UndoActionPtr finish(std::string text);

private:
    struct Slot {
        Element* element;
        Element::Index pos;
        ElementPtr held;  ///< while the element is off the layer
    };
    /// One operation: `removed` are taken off the layer, then `added` put on it. Both are ordered by position
    struct Change {
        PageRef page;
        Layer* layer;
        std::vector<Slot> removed;  ///< positions before the change
        std::vector<Slot> added;    ///< positions after it
        bool moves = false;         ///< both lists name the same elements (reorder)
    };
    struct Log {
        std::vector<Change> changes;
        std::vector<PageRef> wholePages;
    };
    class Step;

    /// Takes the elements of `from` off the layer and puts those of `to` on it
    static void play(const Change& change, std::vector<Slot>& from, std::vector<Slot>& to);
    static void takeOff(Layer& layer, std::vector<Slot>& slots);
    static void putOn(Layer& layer, std::vector<Slot>& slots);
    static void revert(Document& doc, Log& log);
    static void reapply(Document& doc, Log& log);
    static void tell(const Log& log);
    /// Does the change and notes it
    void apply(Change change);

    Document* doc;
    Log log;
};
