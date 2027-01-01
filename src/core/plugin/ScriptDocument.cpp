#include "ScriptDocument.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, find_if
#include <utility>    // for move

#include "model/Layer.h"              // for Layer
#include "model/XojPage.h"            // for XojPage
#include "model/kinds/ElementKind.h"  // for kindOf
#include "util/Assert.h"              // for xoj_assert

#include "ScriptDocuments.h"  // for ScriptDocuments

namespace xoj::plugin {

namespace {
/// For the main thread, where scripts run
DocumentNumber nextNumber() {
    static uint64_t last = 0;
    return DocumentNumber{++last};
}

void listOf(const auto& all, const ScriptDocument::Wanted& wanted, const PluginData& data,
            std::vector<ElementId>& ids) {
    for (const Element* e: all) {
        if ((!wanted.kind || &xoj::kinds::kindOf(*e) == wanted.kind) &&
            (!wanted.hasData || (data.find(e->getExtras()) != nullptr) == *wanted.hasData)) {
            ids.push_back(e->getElementId());
        }
    }
}

size_t indexOf(const auto& ids, auto id) {
    return static_cast<size_t>(std::find(ids.begin(), ids.end(), id) - ids.begin());
}
}  // namespace

ScriptDocument::ScriptDocument(Document& doc, xoj::edit::DocumentEditor& editor, DocumentWindow* window,
                               std::string plugin):
        doc(doc),
        editor(editor),
        window(window),
        number(nextNumber()),
        data(plugin),
        // PluginController gives the path as id to the second plugin of a name: it says who the user is
        idIsPath(plugin.find_first_of("/\\") != std::string::npos) {}

ScriptDocument* ScriptDocument::of(lua_State* L) {
    const ScriptDocuments* all = ScriptDocuments::of(L);
    return all ? &all->getOpen() : nullptr;
}

ScriptDocument::Reading::Reading(ScriptDocument& self): lock(self.doc) { self.refresh(); }

void ScriptDocument::refresh() {
    if (version == doc.getVersion()) {
        return;
    }
    pages.clear();
    layers.clear();
    elements.reset();
    walks = 0;
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        const XojPage* page = doc.getPage(i).get();
        size_t number = 0;
        for (const Layer* layer: page->getLayers()) {
            layers.emplace(layer->getId(), LayerPlace{layer, page->getId(), number++});
        }
        pages.emplace(page->getId(), PagePlace{page, i});
    }
    version = doc.getVersion();
}

auto ScriptDocument::find(ElementId id) -> Place {
    if (!elements) {
        if (++walks <= WALKS) {
            for (const auto& [_, place]: layers) {
                for (const Element* e: place.layer->getElementsView()) {
                    if (e->getElementId() == id) {
                        return {place.layer, e};
                    }
                }
            }
            return {};
        }
        size_t count = 0;
        for (const auto& [_, place]: layers) {
            count += place.layer->getElementsView().size();
        }
        elements.emplace().reserve(count);
        for (const auto& [_, place]: layers) {
            for (const Element* e: place.layer->getElementsView()) {
                elements->emplace(e->getElementId(), Place{place.layer, e});
            }
        }
    }
    const auto it = elements->find(id);
    return it == elements->end() ? Place{} : it->second;
}

auto ScriptDocument::edit(std::string text, const std::function<bool()>& fn) -> xoj::edit::EditResult {
    if (const auto result = begin(std::move(text)); result != xoj::edit::EditResult::DONE) {
        return result;
    }
    struct Cancelling {
        ~Cancelling() { self.cancel(); }
        ScriptDocument& self;
    } const unlessFinished{*this};
    return fn() ? finish() : xoj::edit::EditResult::CANCELLED;
}

auto ScriptDocument::begin(std::string text) -> xoj::edit::EditResult {
    if (window) {
        window->settle();
    }
    auto result = xoj::edit::EditResult::DONE;
    if (auto begun = editor.begin(std::move(text), result)) {
        openEdit = std::move(begun);
        transaction = &openEdit->getTransaction();
        dataBytes.reset();
    }
    return result;
}

auto ScriptDocument::finish() -> xoj::edit::EditResult {
    xoj_assert(openEdit);
    // Whoever is told of the edit reads the document itself
    transaction = nullptr;
    return editor.finish(std::move(openEdit));
}

void ScriptDocument::cancel() {
    transaction = nullptr;
    openEdit.reset();
}

std::vector<PageId> ScriptDocument::getPages() {
    if (transaction) {
        return transaction->getPages();
    }
    std::vector<PageId> ids;
    const Reading reading(*this);
    ids.reserve(doc.getPageCount());
    for (size_t i = 0; i < doc.getPageCount(); ++i) {
        ids.push_back(doc.getPage(i)->getId());
    }
    return ids;
}

std::vector<LayerId> ScriptDocument::getLayers(PageId page) {
    if (transaction) {
        return transaction->getLayers(page);
    }
    std::vector<LayerId> ids;
    const Reading reading(*this);
    if (const auto it = pages.find(page); it != pages.end()) {
        for (const Layer* layer: it->second.page->getLayers()) {
            ids.push_back(layer->getId());
        }
    }
    return ids;
}

auto ScriptDocument::getPage(PageId id) -> std::optional<PageInfo> {
    if (transaction) {
        const XojPage* page = transaction->getPage(id);
        if (!page) {
            return std::nullopt;
        }
        return PageInfo{indexOf(transaction->getPages(), id), *transaction->getPageSize(id),
                        *transaction->getBackground(id), transaction->getLayerInUse(id), page->getRevision()};
    }
    const Reading reading(*this);
    const auto it = pages.find(id);
    if (it == pages.end()) {
        return std::nullopt;
    }
    const XojPage& page = *it->second.page;
    const Layer::Index used = page.getSelectedLayerId();
    return PageInfo{it->second.number,
                    {page.getWidth(), page.getHeight()},
                    page.getBackground(),
                    used == 0 ? LayerId::NONE : page.getLayers().at(used - 1)->getId(),
                    page.getRevision()};
}

bool ScriptDocument::hasPage(PageId id) {
    if (transaction) {
        return transaction->getPage(id) != nullptr;
    }
    const Reading reading(*this);
    return pages.contains(id);
}

auto ScriptDocument::getLayer(LayerId id) -> std::optional<LayerInfo> {
    if (transaction) {
        const Layer* layer = transaction->getLayer(id);
        if (!layer) {
            return std::nullopt;
        }
        const PageId page = transaction->getPageOf(id);
        return LayerInfo{page, indexOf(transaction->getLayers(page), id), layer->getName(), layer->isVisible()};
    }
    const Reading reading(*this);
    const auto it = layers.find(id);
    if (it == layers.end()) {
        return std::nullopt;
    }
    const auto& [layer, page, number] = it->second;
    return LayerInfo{page, number, layer->getName(), layer->isVisible()};
}

bool ScriptDocument::hasLayer(LayerId id) {
    if (transaction) {
        return transaction->getLayer(id) != nullptr;
    }
    const Reading reading(*this);
    return layers.contains(id);
}

void ScriptDocument::listElements(LayerId id, const Wanted& wanted, std::vector<ElementId>& ids) {
    if (transaction) {
        listOf(transaction->getElements(id), wanted, data, ids);
        return;
    }
    const Reading reading(*this);
    if (const auto it = layers.find(id); it != layers.end()) {
        listOf(it->second.layer->getElementsView(), wanted, data, ids);
    }
}

LayerId ScriptDocument::getLayerOf(ElementId id) {
    if (transaction) {
        return transaction->getLayerOf(id);
    }
    const Reading reading(*this);
    const Layer* layer = find(id).layer;
    return layer ? layer->getId() : LayerId::NONE;
}

std::optional<size_t> ScriptDocument::getPosition(ElementId id) {
    const LayerId layer = getLayerOf(id);
    if (layer == LayerId::NONE) {
        return std::nullopt;
    }
    std::vector<ElementId> ids;
    listElements(layer, {}, ids);
    return indexOf(ids, id);
}

auto ScriptDocument::dataIn(const xoj::Extras* extras) const -> Data {
    if (!extras) {
        return {.exists = false};
    }
    const std::string* text = data.find(*extras);
    return {.text = text ? std::optional(*text) : std::nullopt};
}

auto ScriptDocument::getData(WholeDocument) -> Data {
    if (transaction) {
        return dataIn(&transaction->getDocumentExtras());
    }
    const Reading reading(*this);
    return dataIn(&doc.getExtras());
}

auto ScriptDocument::getData(PageId id) -> Data {
    if (transaction) {
        return dataIn(transaction->getExtras(id));
    }
    const Reading reading(*this);
    const auto it = pages.find(id);
    return dataIn(it == pages.end() ? nullptr : &it->second.page->getExtras());
}

auto ScriptDocument::getData(LayerId id) -> Data {
    if (transaction) {
        return dataIn(transaction->getExtras(id));
    }
    const Reading reading(*this);
    const auto it = layers.find(id);
    return dataIn(it == layers.end() ? nullptr : &it->second.layer->getExtras());
}

auto ScriptDocument::getData(ElementId id) -> Data {
    Data found{.exists = false};
    read(id, [&](const Element& e) { found = dataIn(&e.getExtras()); });
    return found;
}

size_t ScriptDocument::countDataBytes() const {
    size_t bytes = 0;
    const auto add = [&](const xoj::Extras& extras) {
        if (const std::string* text = data.find(extras)) {
            bytes += text->size();
        }
    };
    add(transaction->getDocumentExtras());
    for (const PageId page: transaction->getPages()) {
        add(*transaction->getExtras(page));
        for (const LayerId layer: transaction->getLayers(page)) {
            add(*transaction->getExtras(layer));
            for (const Element* e: transaction->getElements(layer)) {
                add(e->getExtras());
            }
        }
    }
    return bytes;
}

auto ScriptDocument::changeData(xoj::Extras& extras, const std::optional<std::string>& text) -> DataSet {
    const std::string* old = data.find(extras);
    const size_t before = old ? old->size() : 0;
    const size_t after = text ? text->size() : 0;
    if (text) {
        // What a reader would leave out must not be written
        if (idIsPath || !data.canBeWritten()) {
            return DataSet::BAD_ID;
        }
        if (!old && extras.get().size() >= xoj::Extras::MAX_COUNT) {
            return DataSet::TOO_MANY;
        }
    }
    if (!dataBytes) {
        dataBytes = countDataBytes();
    }
    // Copies which the user made may take more already: then it must not grow
    if (after > before && (after > xoj::PluginData::MAX_VALUE_BYTES ||
                           *dataBytes - before + after > xoj::PluginData::MAX_BYTES_PER_DOCUMENT)) {
        return DataSet::TOO_LARGE;
    }
    *dataBytes = *dataBytes - before + after;
    extras = data.with(extras, text);
    return DataSet::DONE;
}

auto ScriptDocument::setData(WholeDocument, const std::optional<std::string>& text) -> DataSet {
    xoj::Extras extras = transaction->getDocumentExtras();
    const DataSet result = changeData(extras, text);
    return result != DataSet::DONE || transaction->setDocumentExtras(std::move(extras)) ? result : DataSet::REFUSED;
}

template <class Id>
auto ScriptDocument::setExtrasOf(Id id, const std::optional<std::string>& text) -> DataSet {
    const xoj::Extras* now = transaction->getExtras(id);
    xoj::Extras extras = now ? *now : xoj::Extras();
    // It is asked first: what was refused must not count
    if (!transaction->setExtras(id, extras)) {
        return DataSet::REFUSED;
    }
    const DataSet result = changeData(extras, text);
    transaction->setExtras(id, std::move(extras));
    return result;
}
auto ScriptDocument::setData(PageId id, const std::optional<std::string>& text) -> DataSet {
    return setExtrasOf(id, text);
}
auto ScriptDocument::setData(LayerId id, const std::optional<std::string>& text) -> DataSet {
    return setExtrasOf(id, text);
}

auto ScriptDocument::setData(ElementId id, const std::optional<std::string>& text) -> DataSet {
    const Element* now = transaction->find(id);
    if (!now) {
        return DataSet::REFUSED;
    }
    if (dataIn(&now->getExtras()).text == text) {
        return DataSet::DONE;  // It needs no copy
    }
    Element* e = transaction->change(id);
    return e ? setData(*e, text) : DataSet::REFUSED;
}

auto ScriptDocument::setData(Element& element, const std::optional<std::string>& text) -> DataSet {
    xoj::Extras extras = element.getExtras();
    const DataSet result = changeData(extras, text);
    element.setExtras(std::move(extras));
    return result;
}

}  // namespace xoj::plugin

#endif
