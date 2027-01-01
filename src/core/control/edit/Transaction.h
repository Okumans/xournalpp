/*
 * Xournal++
 *
 * The changes of one edit, before they are made
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <cstdint>        // for uint64_t
#include <functional>     // for function
#include <memory>         // for shared_ptr, unique_ptr
#include <optional>       // for optional
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <utility>        // for move
#include <vector>         // for vector

#include "model/Element.h"         // for Element, Element::Index, ElementPtr
#include "model/Extras.h"          // for Extras
#include "model/Ids.h"             // for ElementId, LayerId, PageId
#include "model/Layer.h"           // for Layer, Layer::Index
#include "model/PageBackground.h"  // for PageBackground
#include "model/PageRef.h"         // for PageRef
#include "model/PageTransform.h"   // for PageSize
#include "undo/EditRecorder.h"     // for EditRecorder

#include "WorkInProgress.h"  // for WorkInProgress::OpenText

class Document;
class XojPage;

namespace xoj::edit {

/// Why something was not done
enum class Refusal {
    NONE,              ///< It was done
    GONE,              ///< No such page, layer or element (any more)
    BUSY,              ///< The user has it open in the text editor
    NOT_POSSIBLE,      ///< The last page cannot go, for example
    DOCUMENT_CHANGED,  ///< Somebody else has changed the document meanwhile. Nothing works any more
};

/**
 * What the function given to DocumentEditor::edit() changes. Nothing of it is in the document yet, but whoever reads
 * here sees it. The document is changed when the function has returned true, all at once.
 *
 * Pages, layers and elements are named by their ids, and found wherever they are in the document. A function which
 * could not do what it was asked for returns nullptr, NONE or false, and whyNot() tells the reason.
 *
 * Pointers to elements are good until the function returns or the element is removed, and as long as nobody else
 * changes the document: a main loop which runs in the function can do that.
 */
class Transaction {
public:
    static constexpr Element::Index ON_TOP = EditRecorder::ON_TOP;

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction();

    /// Of the last call which could have been refused
    Refusal whyNot() const { return refusal; }

    /// For a function which knows its name only when it has looked at the document
    void setUndoText(std::string text) { undoText = std::move(text); }

    // Elements

    /// To read only: the copy if it is changed already. nullptr if it is gone
    const Element* find(ElementId id);
    /// Bottom first
    std::vector<const Element*> getElements(LayerId layer);
    /**
     * To change: a copy which takes the place of the element, the same one each time, with the id of the element. What
     * is new in this transaction is given itself.
     */
    Element* change(ElementId id);
    /// @param pos its place in what getElements() gives
    ElementId insert(LayerId layer, ElementPtr element, Element::Index pos = ON_TOP);
    bool remove(ElementId id);
    /**
     * To another layer, on any page, or to another place on its own. It is the same element there, with its id.
     * @param pos its place in what getElements() gives afterwards
     */
    bool move(ElementId id, LayerId layer, Element::Index pos = ON_TOP);

    /// NONE if it is gone
    LayerId getLayerOf(ElementId id);
    PageId getPageOf(LayerId id) const;

    // Pages and layers

    std::vector<PageId> getPages() const;
    /// Bottom first
    std::vector<LayerId> getLayers(PageId page) const;
    /// The one in use. NONE for the background, or if there is no such page
    LayerId getLayerInUse(PageId page) const;
    /// nullptr if there is no such page
    const PageBackground* getBackground(PageId page) const;
    std::optional<xoj::PageSize> getPageSize(PageId page) const;
    /// For what cannot be changed here: its revision, and the name of a layer and whether it is visible. nullptr if it
    /// is gone. What is on it is not what this transaction has made of it
    const XojPage* getPage(PageId page) const;
    const Layer* getLayer(LayerId layer);

    /// @param page a new one, with what is on it. It belongs to the transaction from now on
    /// @param number the one which it gets, at most the count of the pages
    PageId insertPage(PageRef page, size_t number);
    /// Many, which follow each other. All of them or, if one of them is no new page, nothing. Those of another document
    /// are new when it has let go of them, see Document::clear()
    bool insertPages(const std::vector<PageRef>& pages, size_t number);
    /// All of them or, if one is not there or none would be left, nothing
    bool removePages(const std::vector<PageId>& pages);
    /// As one block in the order they have now, to before the page which has this number now
    bool movePages(const std::vector<PageId>& pages, size_t before);
    bool setBackground(PageId page, PageBackground background);
    bool setPageSize(PageId page, xoj::PageSize size);

    // What plugins and later versions keep on them, see xoj::Extras. That of an element is part of it: change() it

    /// nullptr if it is gone
    const xoj::Extras* getExtras(PageId page) const;
    const xoj::Extras* getExtras(LayerId layer) const;
    const xoj::Extras& getDocumentExtras() const;
    bool setExtras(PageId page, xoj::Extras extras);
    bool setExtras(LayerId layer, xoj::Extras extras);
    bool setDocumentExtras(xoj::Extras extras);

    /// The layer which the user draws on stays in use
    LayerId insertLayer(PageId page, std::unique_ptr<Layer> layer, Layer::Index index);
    /// An empty layer takes the place of the last one
    bool removeLayer(LayerId layer);
    bool moveLayer(LayerId layer, Layer::Index newIndex);

private:
    friend class DocumentEditor;

    struct StagedPage;
    struct StagedLayer;
    struct Item;
    /// Where an element is which nobody has touched
    struct Place {
        StagedLayer* layer = nullptr;
        Element* element = nullptr;
    };

    Transaction(Document& doc, const WorkInProgress& work, std::string undoText);

    // For DocumentEditor, when the function has returned

    bool isDocumentUnchanged() const;
    /// Leaves out what is no change. @return false if nothing is left
    bool reduce();
    /// The user has opened something in the text editor which this would change
    bool concernsOpenText(const WorkInProgress& work) const;
    /// Where elements are inserted, replaced or removed
    std::vector<PageRef> getPagesOfElements() const;
    /// Under the lock of the recorder
    void apply(EditRecorder& edit);

    /// Notes the reason. @return whether there is none
    bool allows(Refusal reason);
    Refusal document() const;

    static bool isGone(const StagedLayer& layer);
    bool isOpen(const StagedLayer& layer) const;
    StagedPage* findPage(PageId id) const;
    StagedLayer* findLayer(LayerId id) const;
    StagedPage& stage(PageRef page, bool isNew);
    StagedLayer& stage(StagedPage& page, Layer& layer, bool isNew);
    Place locate(ElementId id);
    void index(StagedLayer& layer);
    /// The elements of the layer as they will be, by the objects which they have now
    std::vector<const Element*>& orderOf(StagedLayer& layer);
    /// What takes the place of an element in the list of the layer: it, its copy, or nullptr
    const Element* shownFor(const StagedLayer& layer, const Element* element) const;
    void putInOrder(StagedLayer& layer, const Element* element, Element::Index pos);
    /// Whether the element, which is on the layer, would not get another place by a move to this one
    bool isAt(StagedLayer& layer, const Element* element, Element::Index pos);
    /// For an element which leaves its place on `from` for `pos` on `to`: not many of them may look at all others
    void takeOut(StagedLayer& from, const Element* original, const StagedLayer* to, Element::Index pos);

    struct SplitPages {
        std::vector<StagedPage*> named;
        std::vector<StagedPage*> others;
    };
    /// All of them can come into the document
    bool areNew(const std::vector<PageRef>& pages) const;
    /// Both in the order they have
    SplitPages splitPages(const std::vector<PageId>& ids) const;
    /// Whether all are there
    bool allOfThem(const std::vector<PageId>& ids);
    void beginLayerChange(StagedPage& page);
    void insertLayer(StagedPage& page, std::unique_ptr<Layer> layer, size_t index);

    /// The pages and layers are others than those in the document, or in another order
    bool changesStructure() const;
    static bool changesPaper(const StagedPage& page);
    /// Of this page, or of a layer on it
    static bool changesExtras(const StagedPage& page);

    Document& doc;
    const uint64_t documentVersion;
    std::string undoText;
    std::optional<WorkInProgress::OpenText> openText;
    Refusal refusal = Refusal::NONE;

    std::vector<std::unique_ptr<StagedPage>> allPages;  ///< Those too which were removed
    std::vector<StagedPage*> pages;
    std::unordered_map<PageId, StagedPage*> pagesById;
    std::unordered_map<LayerId, std::unique_ptr<StagedLayer>> layers;
    std::optional<xoj::Extras> documentExtras;  ///< If they were set
    std::unordered_map<ElementId, Item> items;  ///< What is changed, inserted or removed

    /// The first few elements are looked for one after the other. Whoever asks for more gets a table
    static constexpr int WALKS = 4;
    int walks = 0;
    std::optional<std::unordered_map<ElementId, Place>> table;

    /// What happens to pages and layers, in the order in which it was asked for
    std::vector<std::function<void(EditRecorder&)>> structure;
    /// What the last one which inserts pages will insert
    struct NewPages {
        std::shared_ptr<std::vector<PageRef>> pages;
        size_t number;  ///< Of the first one
        size_t steps;   ///< The length of `structure` then. If it is longer now, something came after it
    };
    std::optional<NewPages> newPages;
};

}  // namespace xoj::edit
