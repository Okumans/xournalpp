/*
 * Xournal++
 *
 * The document as the script of one plugin sees it, by ids: with its own changes while it edits, else as it is
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <cstddef>        // for size_t
#include <cstdint>        // for uint64_t
#include <functional>     // for function
#include <memory>         // for unique_ptr
#include <optional>       // for optional
#include <shared_mutex>   // for shared_lock
#include <string>         // for string
#include <string_view>    // for string_view
#include <unordered_map>  // for unordered_map
#include <vector>         // for vector

#include "control/edit/DocumentEditor.h"  // for DocumentEditor, EditResult
#include "control/edit/Transaction.h"     // for Transaction, Refusal
#include "model/Document.h"               // for Document
#include "model/Element.h"                // for Element
#include "model/Ids.h"                    // for ElementId, LayerId, PageId
#include "model/PageBackground.h"         // for PageBackground
#include "model/PageTransform.h"          // for PageSize
#include "model/PluginData.h"             // for PluginData

extern "C" {
#include <lua.h>  // for lua_State
}

class Layer;
class XojPage;
namespace xoj::kinds {
class ElementKind;
}

namespace xoj::plugin {

/// What only a window has
class DocumentWindow {
public:
    virtual ~DocumentWindow() = default;
    /// Before an edit. If the user asked for it, what they have typed so far is written into the document
    virtual void settle() = 0;
    /// NONE if there is no window yet
    virtual PageId getCurrentPage() const = 0;
    /// The pages which are chosen in the sidebar, in their order, or else the current page
    virtual std::vector<PageId> getSelectedPages() const = 0;
    virtual std::vector<ElementId> getSelection() const = 0;

    enum class Selected { DONE, BUSY, NOT_IN_USE };
    /// These elements of the layer, which is in use on its page, and no others. None: the selection ends
    virtual Selected select(PageId page, LayerId layer, const std::vector<ElementId>& elements) = 0;
};

/// Names a document for a script. Each has its own, which no other one gets, also when it is gone
enum class DocumentNumber : uint64_t {};

/**
 * One for each document which a script works with, see ScriptDocuments. All its functions may be called with ids of
 * things which are gone: they return nothing then. They lock the document only inside, and give away no pointer into
 * it.
 *
 * Pages, layers and elements are found by tables, which are made again when the document has changed.
 */
class ScriptDocument {
public:
    /// @param window may be nullptr
    /// @param plugin its id, for the data which it keeps in the document
    ScriptDocument(Document& doc, xoj::edit::DocumentEditor& editor, DocumentWindow* window, std::string plugin);
    ScriptDocument(const ScriptDocument&) = delete;
    ScriptDocument& operator=(const ScriptDocument&) = delete;

    /// The open one of this script, or nullptr
    static ScriptDocument* of(lua_State* L);

    DocumentNumber getNumber() const { return number; }
    /// See Document::setShared()
    bool isShared() const { return doc.isShared(); }
    DocumentWindow* getWindow() const { return window; }

    /// Runs `fn` as an edit: until it returns, all functions here see and change what the edit does
    xoj::edit::EditResult edit(std::string text, const std::function<bool()>& fn);
    /// The same until finish() or cancel(), for a document which only the script has: see DocumentEditor::begin().
    /// DONE if it has begun. Destroying this object cancels it
    xoj::edit::EditResult begin(std::string text);
    /// Applies the edit which has begun
    xoj::edit::EditResult finish();
    /// Gives it up. Nothing if there is none
    void cancel();
    /// The edit which runs now, to change something. nullptr if there is none
    xoj::edit::Transaction* getEdit() const { return transaction; }

    std::vector<PageId> getPages();
    /// Bottom first
    std::vector<LayerId> getLayers(PageId page);

    struct PageInfo {
        size_t number = 0;  ///< The first one is 0
        xoj::PageSize size;
        PageBackground background;
        LayerId layerInUse = LayerId::NONE;
        uint64_t revision = 0;
    };
    std::optional<PageInfo> getPage(PageId page);
    bool hasPage(PageId page);

    struct LayerInfo {
        PageId page = PageId::NONE;
        size_t number = 0;  ///< The lowest one is 0
        std::string name;
        bool visible = true;
    };
    std::optional<LayerInfo> getLayer(LayerId layer);
    bool hasLayer(LayerId layer);

    struct Wanted {
        const xoj::kinds::ElementKind* kind = nullptr;  ///< nullptr: every one
        std::optional<bool> hasData;                    ///< of this plugin
    };
    /// Adds those of the layer to `ids`, bottom first
    void listElements(LayerId layer, const Wanted& wanted, std::vector<ElementId>& ids);
    LayerId getLayerOf(ElementId element);
    /// Its place on the layer. The lowest one is 0
    std::optional<size_t> getPosition(ElementId element);

    /// Calls `read` with the element while nobody else can change it. It must not call Lua.
    /// @return false if there is none
    template <class Read>
    bool read(ElementId id, Read&& read) {
        if (transaction) {
            const Element* e = transaction->find(id);
            return e && (read(*e), true);
        }
        const Reading reading(*this);
        const Element* e = find(id).element;
        return e && (read(*e), true);
    }

    // What this plugin keeps in the document. Each is a text (JSON), which is not looked into here

    /// In the place of an id
    struct WholeDocument {};
    struct Data {
        bool exists = true;  ///< Whether there is such a thing
        std::optional<std::string> text{};
    };
    Data getData(WholeDocument);
    Data getData(PageId page);
    Data getData(LayerId layer);
    Data getData(ElementId element);

    enum class DataSet { DONE, REFUSED /* see Transaction::whyNot() */, TOO_LARGE, TOO_MANY, BAD_ID };
    /// While an edit runs. No text: there is no data afterwards
    DataSet setData(WholeDocument, const std::optional<std::string>& text);
    DataSet setData(PageId page, const std::optional<std::string>& text);
    DataSet setData(LayerId layer, const std::optional<std::string>& text);
    DataSet setData(ElementId element, const std::optional<std::string>& text);
    /// The same for an element which is still to be inserted
    DataSet setData(Element& element, const std::optional<std::string>& text);

private:
    /// The extras which the thing gets, in the place of `extras`
    DataSet changeData(xoj::Extras& extras, const std::optional<std::string>& text);
    template <class Id>
    DataSet setExtrasOf(Id id, const std::optional<std::string>& text);
    size_t countDataBytes() const;
    Data dataIn(const xoj::Extras* extras) const;

    struct Place {
        const Layer* layer = nullptr;
        const Element* element = nullptr;
    };
    struct PagePlace {
        const XojPage* page;
        size_t number;
    };
    struct LayerPlace {
        const Layer* layer;
        PageId page;
        size_t number;
    };
    /// The shared lock, and tables of what the document has now
    class Reading {
    public:
        explicit Reading(ScriptDocument& self);

    private:
        std::shared_lock<const Document> lock;
    };

    void refresh();
    /// With the lock
    Place find(ElementId id);

    Document& doc;
    xoj::edit::DocumentEditor& editor;
    DocumentWindow* window;
    const DocumentNumber number;
    std::unique_ptr<xoj::edit::DocumentEditor::OpenEdit> openEdit;
    xoj::edit::Transaction* transaction = nullptr;  ///< Of `openEdit`

    xoj::PluginData data;
    bool idIsPath;  ///< The plugin has no id which may be written into a document
    /// Of the edit which runs: what the data of this plugin take, counted when the first is set. What else the edit
    /// removes is not taken off: that could not be told without counting again each time
    std::optional<size_t> dataBytes;

    /// The version of the document for which the tables are right
    std::optional<uint64_t> version;
    std::unordered_map<PageId, PagePlace> pages;
    std::unordered_map<LayerId, LayerPlace> layers;
    /// Like Transaction: the first few elements are looked for one after the other
    static constexpr int WALKS = 4;
    int walks = 0;
    std::optional<std::unordered_map<ElementId, Place>> elements;
};

}  // namespace xoj::plugin

#endif
