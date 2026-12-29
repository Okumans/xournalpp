/*
 * Xournal++
 *
 * Makes changes to the pages of the document and to their layers, and writes the undo step for them itself
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "model/DocumentWrite.h"             // for DocumentWrite
#include "model/Element.h"                   // for Element, Element::Index, ElementPtr
#include "model/ElementInsertionPosition.h"  // for InsertionOrder, InsertionOrderRef
#include "model/Extras.h"                    // for Extras
#include "model/Layer.h"                     // for Layer, Layer::Index
#include "model/PageBackground.h"            // for PageBackground
#include "model/PageRef.h"                   // for PageRef
#include "model/PageTransform.h"             // for PageSize

#include "BoundArrows.h"  // for MovedArrows
#include "UndoAction.h"   // for UndoActionPtr

class Control;
class Document;

/**
 * Whoever changes what is on a layer, the layers of a page, the size or background of a page or the list of pages asks
 * the recorder. It notes each operation as it happens, with the positions of that moment, so undoing them in reverse
 * order is exact. The elements, layers and pages it takes off stay alive, and undo puts the very same objects back:
 * older undo steps may point at them.
 *
 * A recorder may live as long as a gesture; the document is locked only inside its functions, so the caller must not
 * hold the lock (but see Together). It tells no listener about what it does: the caller calls tell(), or redraws as it
 * sees fit if only elements and layers have changed. Undo, redo and rollback() do tell them.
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

    /// What becomes of the arrows which are bound to the elements it changes
    enum class Arrows {
        /// They follow under the same lock as the change, so nobody sees one beside its shape
        FOLLOW,
        /// They stay: the elements are only taken off for a while. Who puts them back changed lets the arrows follow
        STAY
    };

    explicit EditRecorder(Document& doc, Arrows arrows = Arrows::FOLLOW);
    ~EditRecorder();
    EditRecorder(EditRecorder&&) noexcept;
    EditRecorder& operator=(EditRecorder&&) noexcept;

    /**
     * Locks the document for as long as it lives, and the functions of the recorder do not: for edits which nobody may
     * see half done, or which belong together with a change that the recorder does not make. Not with rollback() and
     * finish(), which tell the pages.
     */
    class Together {
    public:
        explicit Together(EditRecorder& recorder);
        ~Together();
        Together(const Together&) = delete;
        Together& operator=(const Together&) = delete;

        /// The lock, for the changes which the recorder does not make
        const DocumentWrite& getWrite() const { return write; }

    private:
        EditRecorder& recorder;
        DocumentWrite write;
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

    // Pages. The view only follows if it is told, so tell() goes with these. A document needs a page: the caller sees
    // to it that one is left

    /// The first of them gets this number, the others follow
    void insertPages(const std::vector<PageRef>& pages, size_t number);
    /// In any order. Those which are not in the document are left out
    void removePages(const std::vector<PageRef>& pages);
    /// Takes them, as one block in the order they have now, to before the page which has this number now. The page
    /// count is the end
    void movePages(const std::vector<PageRef>& pages, size_t before);
    void setPageSize(const PageRef& page, xoj::PageSize size);
    void setBackground(const PageRef& page, PageBackground background);
    /// Both at once, for a background which comes with a size
    void setBackground(const PageRef& page, PageBackground background, xoj::PageSize size);

    // What plugins and later versions keep, see xoj::Extras. That of an element comes with it: replace() it

    void setExtras(const PageRef& page, xoj::Extras extras);
    void setExtras(const PageRef& page, Layer& layer, xoj::Extras extras);
    void setDocumentExtras(xoj::Extras extras);

    /// Undo and redo redraw this page as a whole, besides telling about the elements
    void changesWholePage(const PageRef& page);

    /// Tells the listeners of the pages and of the document about all of it, as undo and redo do. Not with the document
    /// locked
    void tell();

    /// Takes all of it back, as for a cancelled gesture
    void rollback();
    /// The same, but tells no page, like the functions which make changes
    void takeBack();
    /**
     * One undo step for all of it, and the recorder is empty again. nullptr if no change was asked for. A step is
     * also made if what was to be taken off had already left its layer: the user did something which undo answers to.
     * Tells the listeners of the pages about the arrows which followed. Not with the document locked
     */
    [[nodiscard]] UndoActionPtr finish(std::string text);
    /// The arrows which followed since the last time, for who tells the listeners after finish(). That tells nobody
    /// then
    [[nodiscard]] xoj::undo::MovedArrows takeMovedArrows() { return std::exchange(movedArrows, {}); }

private:
    class Operation;
    class ElementsOperation;
    class LayerOperation;
    class UseLayerOperation;
    class ArrowsOperation;
    class PagesOperation;
    class MovePagesOperation;
    class PaperOperation;
    class ExtrasOperation;
    class Step;

    struct Log {
        Log();
        ~Log();
        Log(Log&&) noexcept;
        Log& operator=(Log&&) noexcept;

        void prepare();
        void undo(const DocumentWrite& write);
        void redo(const DocumentWrite& write);
        void tell(const Document& doc);
        void tellPageList();
        bool changesPageList() const;
        PageRef getNewPage() const;

        std::vector<std::unique_ptr<Operation>> operations;
        std::vector<PageRef> wholePages;
        bool undone = false;
    };

    /// Calls it with the lock: the one of Together, or one of its own
    template <class Change>
    void locked(Change&& change);
    /// At the end of the lock: the arrows on the pages in `arrowPages`
    void letArrowsFollow(const DocumentWrite& write);
    /// They may have to
    void noteArrows(const Operation& operation);
    /// Does the operation and notes it
    void apply(std::unique_ptr<Operation> operation);

    Document* doc;
    Arrows arrows;
    const Together* together = nullptr;  ///< while there is one
    Log log;
    std::vector<PageRef> arrowPages;     ///< where an element has changed which an arrow may be bound to
    xoj::undo::MovedArrows movedArrows;  ///< not told yet
};
