/*
 * Xournal++
 *
 * Makes changes to the layers of pages and writes the undo step for them itself
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "model/Element.h"                   // for Element, Element::Index, ElementPtr
#include "model/ElementInsertionPosition.h"  // for InsertionOrder, InsertionOrderRef
#include "model/Layer.h"                     // for Layer, Layer::Index
#include "model/PageRef.h"                   // for PageRef

#include "UndoAction.h"  // for UndoActionPtr

class Control;
class Document;

/**
 * Whoever changes what is on a layer, or the layers of a page, asks the recorder. It notes each operation as it
 * happens, with the positions of that moment, so undoing them in reverse order is exact. The elements and layers it
 * takes off stay alive, and undo puts the very same objects back: older undo steps may point at them.
 *
 * A recorder may live as long as a gesture; the document is locked only inside its functions, so the caller must not
 * hold the lock (but see Together). It tells no page listener about what it does: the caller redraws as it sees fit.
 * Undo, redo and rollback() do tell them.
 */
class EditRecorder {
public:
    /// Puts an element on top of everything else
    static constexpr Element::Index ON_TOP = std::numeric_limits<Element::Index>::max();

    /// What an element is which takes the place of another one
    enum class Identity {
        /// Another element, with the id it has: a piece which the eraser left
        OTHER,
        /// The same element for the user, only changed: it gets the id of the old one, so whoever knows that finds it.
        /// Undo and redo exchange the two, which are never on a page together
        SAME
    };

    /// One element taken off a layer, and what takes its place at the same depth (nothing to remove it)
    struct Replacement {
        const Element* old;
        std::vector<ElementPtr> by;
        Identity identity = Identity::OTHER;  ///< SAME for a single one only
    };

    explicit EditRecorder(Document& doc);
    ~EditRecorder();
    EditRecorder(EditRecorder&&) noexcept;
    EditRecorder& operator=(EditRecorder&&) noexcept;

    /**
     * Locks the document for as long as it lives, and the functions of the recorder do not: for edits which nobody may
     * see half done, or which belong together with a change that the recorder does not make. Not with rollback(), which
     * tells the pages.
     */
    class Together {
    public:
        explicit Together(EditRecorder& recorder);
        ~Together();
        Together(const Together&) = delete;
        Together& operator=(const Together&) = delete;

    private:
        EditRecorder& recorder;
        std::unique_lock<Document> lock;
    };

    // Elements

    Element* insert(const PageRef& page, Layer& layer, ElementPtr element, Element::Index pos = ON_TOP);
    /// Many at once: each to its position in the resulting list, as Layer::insertElements()
    void insert(const PageRef& page, Layer& layer, InsertionOrder elements);
    /// Many at once: one pass over the layer. Elements which are not on it are left out
    void remove(const PageRef& page, Layer& layer, std::span<const Element* const> elements);
    /// Many at once, as remove()
    void replace(const PageRef& page, Layer& layer, std::vector<Replacement> replacements);
    void replace(const PageRef& page, Layer& layer, const Element* old, ElementPtr by, Identity identity);
    /// Takes elements to another layer, or elsewhere on their own: each to its position in the resulting list. Nothing
    /// is changed or noted if all of them are there already
    void move(const PageRef& page, Layer& layer, const PageRef& targetPage, Layer& target,
              const InsertionOrderRef& places);

    // Layers. The one which was inserted or moved is in use afterwards, and the top one after a removal

    Layer* insertLayer(const PageRef& page, std::unique_ptr<Layer> layer, Layer::Index index);
    /// The only layer of a page is replaced by an empty one
    void removeLayer(const PageRef& page, Layer& layer);
    void moveLayer(const PageRef& page, Layer& layer, Layer::Index newIndex);
    /// Another layer is in use, 0 for the background. Undo goes back to the one before
    void useLayer(const PageRef& page, Layer::Index id);

    /// Undo and redo redraw this page as a whole, besides telling about the elements
    void changesWholePage(const PageRef& page);

    /// Tells the pages about all of it, as undo and redo do. For callers which know nothing better
    void tell() const;

    /// Takes all of it back, as for a cancelled gesture
    void rollback();
    /// The same, but tells no page, like the functions which make changes
    void takeBack();
    /**
     * One undo step for all of it, and the recorder is empty again. nullptr if no change was asked for. A step is
     * also made if what was to be taken off had already left its layer: the user did something which undo answers to
     */
    [[nodiscard]] UndoActionPtr finish(std::string text);

private:
    class Operation;
    class ElementsOperation;
    class LayerOperation;
    class UseLayerOperation;
    class Step;

    struct Log {
        Log();
        ~Log();
        Log(Log&&) noexcept;
        Log& operator=(Log&&) noexcept;

        void undo();
        void redo();
        void tell() const;

        std::vector<std::unique_ptr<Operation>> operations;
        std::vector<PageRef> wholePages;
    };

    auto lockUnlessTogether() -> std::unique_lock<Document>;
    /// Does the operation and notes it
    void apply(std::unique_ptr<Operation> operation);

    Document* doc;
    bool together = false;
    Log log;
};
