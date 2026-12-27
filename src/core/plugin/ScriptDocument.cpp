#include "ScriptDocument.h"

#include "config-features.h"  // for ENABLE_PLUGINS

#ifdef ENABLE_PLUGINS

#include <algorithm>  // for find, find_if
#include <utility>    // for move

#include "control/edit/DocumentEditor.h"  // for DocumentEditor, EditResult
#include "model/Layer.h"                  // for Layer
#include "model/XojPage.h"                // for XojPage
#include "model/kinds/ElementKind.h"      // for kindOf

namespace xoj::plugin {

namespace {
constexpr const char* REGISTRY_KEY = "Xournalpp_Document";

void listOf(const auto& all, const xoj::kinds::ElementKind* kind, std::vector<ElementId>& ids) {
    for (const Element* e: all) {
        if (!kind || &xoj::kinds::kindOf(*e) == kind) {
            ids.push_back(e->getElementId());
        }
    }
}

size_t indexOf(const auto& ids, auto id) {
    return static_cast<size_t>(std::find(ids.begin(), ids.end(), id) - ids.begin());
}
}  // namespace

ScriptDocument::ScriptDocument(Document& doc, xoj::edit::DocumentEditor& editor, DocumentWindow* window):
        doc(doc), editor(editor), window(window) {}

ScriptDocument* ScriptDocument::of(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
    auto* self = static_cast<ScriptDocument*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return self;
}

void ScriptDocument::setFor(lua_State* L, ScriptDocument* document) {
    if (document) {
        lua_pushlightuserdata(L, document);
    } else {
        lua_pushnil(L);
    }
    lua_setfield(L, LUA_REGISTRYINDEX, REGISTRY_KEY);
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
    struct Running {
        explicit Running(ScriptDocument& self): self(self) {}
        ~Running() { self.transaction = nullptr; }
        ScriptDocument& self;
    };
    if (window) {
        window->settle();
    }
    return editor.edit(std::move(text), [&](xoj::edit::Transaction& t) {
        const Running running(*this);
        transaction = &t;
        return fn();
    });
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

void ScriptDocument::listElements(LayerId id, const xoj::kinds::ElementKind* kind, std::vector<ElementId>& ids) {
    if (transaction) {
        listOf(transaction->getElements(id), kind, ids);
        return;
    }
    const Reading reading(*this);
    if (const auto it = layers.find(id); it != layers.end()) {
        listOf(it->second.layer->getElementsView(), kind, ids);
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
    listElements(layer, nullptr, ids);
    return indexOf(ids, id);
}

}  // namespace xoj::plugin

#endif
