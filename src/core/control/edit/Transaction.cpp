#include "Transaction.h"

#include <algorithm>      // for all_of, any_of, count_if, equal, find, min, none_of
#include <cstddef>        // for ptrdiff_t
#include <string>         // for string
#include <unordered_set>  // for unordered_set
#include <utility>        // for exchange, move

#include <glib.h>  // for g_string_free

#include "model/Document.h"                       // for Document
#include "model/ElementInsertionPosition.h"       // for InsertionOrder
#include "model/XojPage.h"                        // for XojPage
#include "util/Assert.h"                          // for xoj_assert
#include "util/Length.h"                          // for isUsableLength
#include "util/serializing/BinObjectEncoding.h"   // for BinObjectEncoding
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

namespace xoj::edit {

struct Transaction::StagedPage {
    PageRef page;
    bool isNew = false;
    bool gone = false;
    std::vector<StagedLayer*> layers;
    StagedLayer* inUse = nullptr;  ///< nullptr: the background
    bool layersMoved = false;      ///< One came, went or got another place
    PageBackground background;
    xoj::PageSize size;
    std::optional<xoj::Extras> extras;  ///< If they were set
};

struct Transaction::StagedLayer {
    LayerId id;
    Layer* layer;
    StagedPage* page;
    std::unique_ptr<Layer> made;  ///< Until the document gets it
    bool isNew = false;           ///< It, or its page: nobody else knows its elements
    bool gone = false;
    /// The elements which it will have, by the objects they have now. Made when the first one is inserted
    std::optional<std::vector<const Element*>> order;
    bool hasRemoved = false;  ///< `order` may have some which were removed
    bool touched = false;     ///< Some of its elements are among the items
    std::optional<xoj::Extras> extras;  ///< If they were set
};

struct Transaction::Item {
    StagedLayer* layer = nullptr;       ///< Where it will be
    const Element* original = nullptr;  ///< On its layer now. nullptr: it is new
    ElementPtr changed;                 ///< The copy or the new element. nullptr: it is removed
    /// If it is moved, where the original is. Then this goes, and the copy comes as a new one does, with the same id
    StagedLayer* from = nullptr;

    /// `changed` stands in the order of the layer itself
    bool isPutThere() const { return !original || from; }
    /// The layer which has the original
    StagedLayer* source() const { return from ? from : layer; }
    /// The copy is given up, and the original is removed
    void removeOriginal() {
        layer = source();
        from = nullptr;
        changed.reset();
        layer->hasRemoved = true;
    }
};

static auto bytesOf(const Element& element) -> std::string {
    element.getBoundingBox();  // serialize() writes the cached size as it is
    ObjectOutputStream out(new BinObjectEncoding());
    element.serialize(out);
    GString* data = out.stealData();
    std::string bytes(data->str, data->len);
    g_string_free(data, true);
    return bytes;
}

static auto isSame(const Element& a, const Element& b) -> bool {
    // First what is cheap to compare
    return a.getColor() == b.getColor() && a.getBoundingBox() == b.getBoundingBox() && bytesOf(a) == bytesOf(b);
}

Transaction::Transaction(Document& doc, const WorkInProgress& work, std::string undoText):
        doc(doc), documentVersion(doc.getVersion()), undoText(std::move(undoText)), openText(work.getOpenText()) {
    const size_t count = doc.getPageCount();
    this->pages.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        this->pages.push_back(&stage(doc.getPage(i), false));
    }
}

Transaction::~Transaction() = default;

auto Transaction::stage(PageRef page, bool isNew) -> StagedPage& {
    auto& staged = *this->allPages.emplace_back(std::make_unique<StagedPage>());
    staged.isNew = isNew;
    staged.background = page->getBackground();
    staged.size = {page->getWidth(), page->getHeight()};
    this->pagesById[page->getId()] = &staged;
    for (Layer* layer: page->getLayers()) {
        staged.layers.push_back(&stage(staged, *layer, isNew));
    }
    const Layer::Index used = page->getSelectedLayerId();
    staged.inUse = used == 0 ? nullptr : staged.layers.at(used - 1);
    staged.page = std::move(page);
    return staged;
}

auto Transaction::stage(StagedPage& page, Layer& layer, bool isNew) -> StagedLayer& {
    auto& staged = this->layers[layer.getId()];
    staged = std::make_unique<StagedLayer>();
    staged->id = layer.getId();
    staged->layer = &layer;
    staged->page = &page;
    staged->isNew = isNew;
    if (this->table) {
        index(*staged);
    }
    return *staged;
}

bool Transaction::isDocumentUnchanged() const { return this->doc.getVersion() == this->documentVersion; }

auto Transaction::document() const -> Refusal {
    return isDocumentUnchanged() ? Refusal::NONE : Refusal::DOCUMENT_CHANGED;
}

bool Transaction::allows(Refusal reason) {
    this->refusal = reason;
    return reason == Refusal::NONE;
}

auto Transaction::findPage(PageId id) const -> StagedPage* {
    const auto it = this->pagesById.find(id);
    return it == this->pagesById.end() || it->second->gone ? nullptr : it->second;
}

bool Transaction::isGone(const StagedLayer& layer) { return layer.gone || layer.page->gone; }

auto Transaction::findLayer(LayerId id) const -> StagedLayer* {
    const auto it = this->layers.find(id);
    return it == this->layers.end() || isGone(*it->second) ? nullptr : it->second.get();
}

bool Transaction::isOpen(const StagedLayer& layer) const { return this->openText && this->openText->layer == layer.id; }

void Transaction::index(StagedLayer& layer) {
    for (const ElementPtr& e: layer.layer->getElements()) {
        this->table->emplace(e->getElementId(), Place{&layer, e.get()});
    }
}

auto Transaction::locate(ElementId id) -> Place {
    if (!this->table) {
        if (++this->walks <= WALKS) {
            for (const auto& [_, layer]: this->layers) {
                if (isGone(*layer)) {
                    continue;
                }
                for (const ElementPtr& e: layer->layer->getElements()) {
                    if (e->getElementId() == id) {
                        return {layer.get(), e.get()};
                    }
                }
            }
            return {};
        }
        size_t count = 0;
        for (const auto& [_, layer]: this->layers) {
            count += layer->layer->getElementsView().size();
        }
        this->table.emplace().reserve(count);
        for (const auto& [_, layer]: this->layers) {
            index(*layer);
        }
    }
    const auto it = this->table->find(id);
    return it == this->table->end() || isGone(*it->second.layer) ? Place{} : it->second;
}

auto Transaction::shownFor(const StagedLayer& layer, const Element* element) const -> const Element* {
    const auto it = this->items.find(element->getElementId());
    if (it == this->items.end()) {
        return element;
    }
    const Item& item = it->second;
    if (item.from && (item.layer != &layer || element == item.original)) {
        return nullptr;  // It has left this place
    }
    return item.changed.get();
}

auto Transaction::find(ElementId id) -> const Element* {
    if (!allows(document())) {
        return nullptr;
    }
    const Element* found = nullptr;
    if (const auto it = this->items.find(id); it != this->items.end()) {
        found = isGone(*it->second.layer) ? nullptr : it->second.changed.get();
    } else {
        found = locate(id).element;
    }
    allows(found ? Refusal::NONE : Refusal::GONE);
    return found;
}

auto Transaction::getElements(LayerId id) -> std::vector<const Element*> {
    std::vector<const Element*> elements;
    const StagedLayer* layer = allows(document()) ? findLayer(id) : nullptr;
    if (!layer) {
        if (this->refusal == Refusal::NONE) {
            allows(Refusal::GONE);
        }
        return elements;
    }
    if (layer->order) {
        elements = *layer->order;
    } else {
        elements = layer->layer->getElementsView().clone();
    }
    if (layer->touched) {
        for (const Element*& e: elements) {
            e = shownFor(*layer, e);
        }
        std::erase(elements, nullptr);
    }
    return elements;
}

auto Transaction::change(ElementId id) -> Element* {
    if (!allows(document())) {
        return nullptr;
    }
    if (const auto it = this->items.find(id); it != this->items.end()) {
        Element* changed = isGone(*it->second.layer) ? nullptr : it->second.changed.get();
        allows(changed ? Refusal::NONE : Refusal::GONE);
        return changed;
    }
    const Place place = locate(id);
    if (!allows(!place.element                                  ? Refusal::GONE :
                this->openText && this->openText->element == id ? Refusal::BUSY :
                                                                  Refusal::NONE)) {
        return nullptr;
    }
    if (place.layer->isNew) {
        return place.element;
    }
    place.layer->touched = true;
    return this->items.emplace(id, Item{place.layer, place.element, place.element->cloneWithId()})
            .first->second.changed.get();
}

auto Transaction::orderOf(StagedLayer& layer) -> std::vector<const Element*>& {
    if (!layer.order) {
        layer.order = layer.layer->getElementsView().clone();
    }
    if (std::exchange(layer.hasRemoved, false)) {
        std::erase_if(*layer.order, [&](const Element* e) { return !shownFor(layer, e); });
    }
    return *layer.order;
}

void Transaction::putInOrder(StagedLayer& layer, const Element* element, Element::Index pos) {
    if (pos == ON_TOP) {
        if (!layer.order) {
            layer.order = layer.layer->getElementsView().clone();
        }
        layer.order->push_back(element);
    } else {
        auto& order = orderOf(layer);
        order.insert(order.begin() + std::min(pos, static_cast<Element::Index>(order.size())), element);
    }
    layer.touched = true;
}

bool Transaction::isAt(StagedLayer& layer, const Element* element, Element::Index pos) {
    if (pos != ON_TOP) {
        const auto& order = orderOf(layer);
        return order[std::min(static_cast<size_t>(pos), order.size() - 1)] == element;
    }
    if (!layer.order) {
        return layer.layer->getElementsView().back() == element;
    }
    const auto top = std::find_if(layer.order->rbegin(), layer.order->rend(),
                                  [&](const Element* e) { return shownFor(layer, e) != nullptr; });
    return *top == element;
}

void Transaction::takeOut(StagedLayer& from, const Element* original, const StagedLayer* to, Element::Index pos) {
    if (&from == to && pos != ON_TOP) {
        std::erase(orderOf(from), original);  // It would be asked for at once, and look at all of them
    } else {
        from.hasRemoved = true;
    }
}

auto Transaction::insert(LayerId id, ElementPtr element, Element::Index pos) -> ElementId {
    if (!allows(document())) {
        return ElementId::NONE;
    }
    StagedLayer* layer = findLayer(id);
    if (!allows(!layer                                                               ? Refusal::GONE :
                !element || pos < 0 || this->items.contains(element->getElementId()) ? Refusal::NOT_POSSIBLE :
                                                                                       Refusal::NONE)) {
        return ElementId::NONE;
    }
    const ElementId name = element->getElementId();
    putInOrder(*layer, element.get(), pos);
    this->items.emplace(name, Item{layer, nullptr, std::move(element)});
    return name;
}

bool Transaction::remove(ElementId id) {
    if (!allows(document())) {
        return false;
    }
    if (const auto it = this->items.find(id); it != this->items.end()) {
        Item& item = it->second;
        if (!allows(isGone(*item.layer) || !item.changed ? Refusal::GONE : Refusal::NONE)) {
            return false;
        }
        if (item.isPutThere()) {
            std::erase(*item.layer->order, item.changed.get());
        }
        if (item.original) {
            item.removeOriginal();
        } else {
            this->items.erase(it);
        }
        return true;
    }
    const Place place = locate(id);
    if (!allows(!place.element                                  ? Refusal::GONE :
                this->openText && this->openText->element == id ? Refusal::BUSY :
                                                                  Refusal::NONE)) {
        return false;
    }
    place.layer->touched = true;
    place.layer->hasRemoved = true;
    this->items.emplace(id, Item{place.layer, place.element, nullptr});
    return true;
}

bool Transaction::move(ElementId id, LayerId layerId, Element::Index pos) {
    if (!allows(document())) {
        return false;
    }
    StagedLayer* target = findLayer(layerId);
    if (!allows(!target ? Refusal::GONE : pos < 0 ? Refusal::NOT_POSSIBLE : Refusal::NONE)) {
        return false;
    }
    if (const auto it = this->items.find(id); it != this->items.end()) {
        Item& item = it->second;
        if (!allows(isGone(*item.layer) || !item.changed ? Refusal::GONE : Refusal::NONE)) {
            return false;
        }
        if (item.isPutThere()) {
            std::erase(*item.layer->order, item.changed.get());
        } else {
            takeOut(*item.layer, item.original, target, pos);
            item.from = item.layer;
        }
        item.layer = target;
        putInOrder(*target, item.changed.get(), pos);
        return true;
    }
    const Place place = locate(id);
    if (!allows(!place.element                                  ? Refusal::GONE :
                this->openText && this->openText->element == id ? Refusal::BUSY :
                                                                  Refusal::NONE)) {
        return false;
    }
    if (place.layer == target && isAt(*target, place.element, pos)) {
        return true;
    }
    place.layer->touched = true;
    takeOut(*place.layer, place.element, target, pos);
    const auto& item = this->items.emplace(id, Item{target, place.element, place.element->cloneWithId(), place.layer})
                               .first->second;
    putInOrder(*target, item.changed.get(), pos);
    return true;
}

auto Transaction::getLayerOf(ElementId id) -> LayerId {
    if (!allows(document())) {
        return LayerId::NONE;
    }
    if (const auto it = this->items.find(id); it != this->items.end()) {
        return isGone(*it->second.layer) || !it->second.changed ? LayerId::NONE : it->second.layer->id;
    }
    const Place place = locate(id);
    return place.layer ? place.layer->id : LayerId::NONE;
}

auto Transaction::getPageOf(LayerId id) const -> PageId {
    const StagedLayer* layer = findLayer(id);
    return layer ? layer->page->page->getId() : PageId::NONE;
}

auto Transaction::getPage(PageId id) const -> const XojPage* {
    const StagedPage* page = findPage(id);
    return page ? page->page.get() : nullptr;
}

auto Transaction::getLayer(LayerId id) -> const Layer* {
    const StagedLayer* layer = allows(document()) ? findLayer(id) : nullptr;
    return layer ? layer->layer : nullptr;
}

auto Transaction::getPages() const -> std::vector<PageId> {
    std::vector<PageId> ids;
    ids.reserve(this->pages.size());
    for (const StagedPage* p: this->pages) {
        ids.push_back(p->page->getId());
    }
    return ids;
}

auto Transaction::getLayers(PageId id) const -> std::vector<LayerId> {
    std::vector<LayerId> ids;
    if (const StagedPage* page = findPage(id)) {
        for (const StagedLayer* l: page->layers) {
            ids.push_back(l->id);
        }
    }
    return ids;
}

auto Transaction::getLayerInUse(PageId id) const -> LayerId {
    const StagedPage* page = findPage(id);
    return page && page->inUse ? page->inUse->id : LayerId::NONE;
}

auto Transaction::getBackground(PageId id) const -> const PageBackground* {
    const StagedPage* page = findPage(id);
    return page ? &page->background : nullptr;
}

auto Transaction::getPageSize(PageId id) const -> std::optional<xoj::PageSize> {
    const StagedPage* page = findPage(id);
    return page ? std::optional(page->size) : std::nullopt;
}

auto Transaction::insertPage(PageRef page, size_t number) -> PageId {
    const XojPage* raw = page.get();
    return insertPages({std::move(page)}, number) ? raw->getId() : PageId::NONE;
}

bool Transaction::areNew(const std::vector<PageRef>& pages) const {
    std::unordered_set<PageId> seen;
    return std::all_of(pages.begin(), pages.end(), [&](const PageRef& page) {
        return page && !page->getDocument() && page->getLayerCount() != 0 && !this->pagesById.contains(page->getId()) &&
               seen.insert(page->getId()).second &&
               std::none_of(page->getLayers().begin(), page->getLayers().end(),
                            [this](const Layer* l) { return this->layers.contains(l->getId()); });
    });
}

bool Transaction::insertPages(const std::vector<PageRef>& pages, size_t number) {
    if (!allows(document()) || !allows(areNew(pages) ? Refusal::NONE : Refusal::NOT_POSSIBLE)) {
        return false;
    }
    if (pages.empty()) {
        return true;
    }
    number = std::min(number, this->pages.size());
    std::vector<StagedPage*> staged;
    staged.reserve(pages.size());
    for (const PageRef& page: pages) {
        staged.push_back(&stage(page, true));
    }
    this->pages.insert(this->pages.begin() + static_cast<std::ptrdiff_t>(number), staged.begin(), staged.end());
    // One after the other, as a script does it: they come and go in one pass too
    if (auto& last = this->newPages;
        last && last->steps == this->structure.size() && number == last->number + last->pages->size()) {
        last->pages->insert(last->pages->end(), pages.begin(), pages.end());
        return true;
    }
    auto all = std::make_shared<std::vector<PageRef>>(pages);
    this->structure.emplace_back([all, number](EditRecorder& edit) { edit.insertPages(*all, number); });
    this->newPages = NewPages{std::move(all), number, this->structure.size()};
    return true;
}

bool Transaction::allOfThem(const std::vector<PageId>& ids) {
    return allows(document()) &&
           allows(std::all_of(ids.begin(), ids.end(), [this](PageId id) { return findPage(id) != nullptr; }) ?
                          Refusal::NONE :
                          Refusal::GONE);
}

auto Transaction::splitPages(const std::vector<PageId>& ids) const -> SplitPages {
    const std::unordered_set<PageId> wanted(ids.begin(), ids.end());
    SplitPages split;
    for (StagedPage* p: this->pages) {
        (wanted.contains(p->page->getId()) ? split.named : split.others).push_back(p);
    }
    return split;
}

static auto refsOf(const auto& staged) -> std::vector<PageRef> {
    std::vector<PageRef> refs;
    refs.reserve(staged.size());
    for (const auto* p: staged) {
        refs.push_back(p->page);
    }
    return refs;
}

bool Transaction::removePages(const std::vector<PageId>& ids) {
    if (!allOfThem(ids)) {
        return false;
    }
    SplitPages split = splitPages(ids);
    if (split.named.empty()) {
        return true;
    }
    const bool open = this->openText &&
                      std::any_of(ids.begin(), ids.end(), [this](PageId id) { return id == this->openText->page; });
    if (!allows(split.others.empty() ? Refusal::NOT_POSSIBLE : open ? Refusal::BUSY : Refusal::NONE)) {
        return false;
    }
    for (StagedPage* p: split.named) {
        p->gone = true;
    }
    this->structure.emplace_back([refs = refsOf(split.named)](EditRecorder& edit) { edit.removePages(refs); });
    this->pages = std::move(split.others);
    return true;
}

bool Transaction::movePages(const std::vector<PageId>& ids, size_t before) {
    if (!allOfThem(ids)) {
        return false;
    }
    before = std::min(before, this->pages.size());
    const SplitPages split = splitPages(ids);
    const auto end = this->pages.begin() + static_cast<std::ptrdiff_t>(before);
    const auto stay = std::count_if(this->pages.begin(), end, [&](const StagedPage* p) {
        return std::find(split.named.begin(), split.named.end(), p) == split.named.end();
    });
    this->pages = split.others;
    this->pages.insert(this->pages.begin() + stay, split.named.begin(), split.named.end());
    this->structure.emplace_back(
            [refs = refsOf(split.named), before](EditRecorder& edit) { edit.movePages(refs, before); });
    return true;
}

bool Transaction::setBackground(PageId id, PageBackground background) {
    StagedPage* page = findPage(id);
    if (!allows(document()) || !allows(page ? Refusal::NONE : Refusal::GONE)) {
        return false;
    }
    page->background = std::move(background);
    return true;
}

bool Transaction::setPageSize(PageId id, xoj::PageSize size) {
    StagedPage* page = findPage(id);
    if (!allows(document()) || !allows(!page ? Refusal::GONE :
                                       xoj::util::isUsableLength(size.width) && xoj::util::isUsableLength(size.height) ?
                                               Refusal::NONE :
                                               Refusal::NOT_POSSIBLE)) {
        return false;
    }
    page->size = size;
    return true;
}

auto Transaction::getExtras(PageId id) const -> const xoj::Extras* {
    const StagedPage* page = findPage(id);
    return !page ? nullptr : page->extras ? &*page->extras : &page->page->getExtras();
}

auto Transaction::getExtras(LayerId id) const -> const xoj::Extras* {
    const StagedLayer* layer = findLayer(id);
    return !layer ? nullptr : layer->extras ? &*layer->extras : &layer->layer->getExtras();
}

auto Transaction::getDocumentExtras() const -> const xoj::Extras& {
    return this->documentExtras ? *this->documentExtras : this->doc.getExtras();
}

bool Transaction::setExtras(PageId id, xoj::Extras extras) {
    StagedPage* page = findPage(id);
    if (!allows(document()) || !allows(page ? Refusal::NONE : Refusal::GONE)) {
        return false;
    }
    page->extras = std::move(extras);
    return true;
}

bool Transaction::setExtras(LayerId id, xoj::Extras extras) {
    StagedLayer* layer = findLayer(id);
    if (!allows(document()) || !allows(layer ? Refusal::NONE : Refusal::GONE)) {
        return false;
    }
    layer->extras = std::move(extras);
    return true;
}

bool Transaction::setDocumentExtras(xoj::Extras extras) {
    if (!allows(document())) {
        return false;
    }
    this->documentExtras = std::move(extras);
    return true;
}

void Transaction::beginLayerChange(StagedPage& page) {
    if (std::exchange(page.layersMoved, true)) {
        return;
    }
    // Which layer is in use is no part of what the recorder notes about layers. So the first step is that another one
    // is, and the last which undo does is to go back to the one before
    this->structure.emplace_back(
            [page = page.page](EditRecorder& edit) { edit.useLayer(page, page->getSelectedLayerId() == 0 ? 1 : 0); });
}

void Transaction::insertLayer(StagedPage& page, std::unique_ptr<Layer> layer, size_t index) {
    beginLayerChange(page);
    StagedLayer& staged = stage(page, *layer, true);
    staged.made = std::move(layer);
    page.layers.insert(page.layers.begin() + static_cast<std::ptrdiff_t>(index), &staged);
    this->structure.emplace_back([page = page.page, &staged, index](EditRecorder& edit) {
        edit.insertLayer(page, std::move(staged.made), index);
    });
}

auto Transaction::insertLayer(PageId id, std::unique_ptr<Layer> layer, Layer::Index index) -> LayerId {
    StagedPage* page = findPage(id);
    if (!allows(document()) ||
        !allows(!page                                                               ? Refusal::GONE :
                !layer || layer->getPage() || this->layers.contains(layer->getId()) ? Refusal::NOT_POSSIBLE :
                                                                                      Refusal::NONE)) {
        return LayerId::NONE;
    }
    const LayerId name = layer->getId();
    insertLayer(*page, std::move(layer), std::min<size_t>(index, page->layers.size()));
    return name;
}

bool Transaction::removeLayer(LayerId id) {
    StagedLayer* layer = findLayer(id);
    if (!allows(document()) || !allows(!layer ? Refusal::GONE : isOpen(*layer) ? Refusal::BUSY : Refusal::NONE)) {
        return false;
    }
    StagedPage& page = *layer->page;
    if (page.layers.size() == 1) {
        insertLayer(page, std::make_unique<Layer>(), 1);
    }
    beginLayerChange(page);
    std::erase(page.layers, layer);
    layer->gone = true;
    if (page.inUse == layer) {
        page.inUse = page.layers.back();
    }
    this->structure.emplace_back(
            [page = page.page, raw = layer->layer](EditRecorder& edit) { edit.removeLayer(page, *raw); });
    return true;
}

bool Transaction::moveLayer(LayerId id, Layer::Index newIndex) {
    StagedLayer* layer = findLayer(id);
    if (!allows(document()) || !allows(layer ? Refusal::NONE : Refusal::GONE)) {
        return false;
    }
    StagedPage& page = *layer->page;
    beginLayerChange(page);
    std::erase(page.layers, layer);
    newIndex = std::min<size_t>(newIndex, page.layers.size());
    page.layers.insert(page.layers.begin() + static_cast<std::ptrdiff_t>(newIndex), layer);
    this->structure.emplace_back([page = page.page, raw = layer->layer, newIndex](EditRecorder& edit) {
        edit.moveLayer(page, *raw, newIndex);
    });
    return true;
}

bool Transaction::changesStructure() const {
    if (this->pages.size() != this->doc.getPageCount()) {
        return true;
    }
    for (size_t i = 0; i < this->pages.size(); ++i) {
        const StagedPage& staged = *this->pages[i];
        if (staged.page != this->doc.getPage(i)) {
            return true;
        }
        const auto& now = staged.page->getLayers();
        if (!std::equal(staged.layers.begin(), staged.layers.end(), now.begin(), now.end(),
                        [](const StagedLayer* a, const Layer* b) { return a->layer == b; })) {
            return true;
        }
    }
    return false;
}

bool Transaction::changesPaper(const StagedPage& page) {
    return page.background != page.page->getBackground() ||
           page.size != xoj::PageSize{page.page->getWidth(), page.page->getHeight()};
}

bool Transaction::changesExtras(const StagedPage& page) {
    return (page.extras && *page.extras != page.page->getExtras()) ||
           std::any_of(page.layers.begin(), page.layers.end(),
                       [](const StagedLayer* l) { return l->extras && *l->extras != l->layer->getExtras(); });
}

bool Transaction::reduce() {
    for (auto& [_, item]: this->items) {
        if (item.from && isGone(*item.layer)) {
            item.removeOriginal();
        } else if (item.from && isGone(*item.from)) {
            // The original goes with its layer
            item.original = nullptr;
            item.from = nullptr;
        }
    }
    std::erase_if(this->items, [](const auto& entry) {
        const Item& item = entry.second;
        return isGone(*item.layer) || (!item.isPutThere() && item.changed && isSame(*item.original, *item.changed));
    });
    if (!changesStructure()) {
        this->structure.clear();
        for (StagedPage* p: this->pages) {
            p->layersMoved = false;
        }
    }
    return !this->items.empty() || !this->structure.empty() || getDocumentExtras() != this->doc.getExtras() ||
           std::any_of(this->pages.begin(), this->pages.end(),
                       [](const StagedPage* p) { return changesPaper(*p) || changesExtras(*p); });
}

bool Transaction::concernsOpenText(const WorkInProgress& work) const {
    const auto open = work.getOpenText();
    if (!open) {
        return false;
    }
    if (this->items.contains(open->element)) {
        return true;
    }
    const auto page = this->pagesById.find(open->page);
    const auto layer = this->layers.find(open->layer);
    return (page != this->pagesById.end() && page->second->gone) ||
           (layer != this->layers.end() && layer->second->gone);
}

auto Transaction::getPagesOfElements() const -> std::vector<PageRef> {
    std::unordered_set<PageRef> all;
    for (const auto& [_, item]: this->items) {
        all.insert(item.layer->page->page);
        all.insert(item.source()->page->page);
    }
    return {all.begin(), all.end()};
}

void Transaction::apply(EditRecorder& edit) {
    for (const auto& change: this->structure) {
        change(edit);
    }
    if (this->documentExtras) {
        edit.setDocumentExtras(std::move(*this->documentExtras));
    }
    std::unordered_map<StagedLayer*, std::vector<EditRecorder::Replacement>> replacements;
    std::unordered_set<StagedLayer*> growing;
    for (const auto& [_, item]: this->items) {
        if (item.isPutThere() && growing.insert(item.layer).second) {
            orderOf(*item.layer);  // As long as the items say what is removed
        }
    }
    for (auto& [_, item]: this->items) {
        if (!item.original) {
            continue;
        }
        auto& r = replacements[item.source()].emplace_back(EditRecorder::Replacement{item.original, {}});
        if (item.changed && !item.from) {
            r.by.push_back(std::move(item.changed));
            r.identity = EditRecorder::Identity::SAME;
        }
    }
    // On all pages, before something comes: what is moved must not be there twice
    for (StagedPage* page: this->pages) {
        for (StagedLayer* layer: page->layers) {
            if (const auto it = replacements.find(layer); it != replacements.end()) {
                edit.replace(page->page, *layer->layer, std::move(it->second));
            }
        }
    }
    for (StagedPage* page: this->pages) {
        if (page->layersMoved) {
            const auto used = std::find(page->layers.begin(), page->layers.end(), page->inUse);
            edit.useLayer(page->page, page->inUse ? static_cast<Layer::Index>(used - page->layers.begin()) + 1 : 0);
        }
        edit.setBackground(page->page, page->background, page->size);
        if (page->extras) {
            edit.setExtras(page->page, std::move(*page->extras));
        }
        for (StagedLayer* layer: page->layers) {
            if (layer->extras) {
                edit.setExtras(page->page, *layer->layer, std::move(*layer->extras));
            }
            InsertionOrder added;
            if (growing.contains(layer)) {
                Element::Index pos = 0;
                for (const Element* e: *layer->order) {
                    const auto it = this->items.find(e->getElementId());
                    if (it != this->items.end() && it->second.isPutThere()) {
                        added.emplace_back(std::move(it->second.changed), pos);
                    }
                    ++pos;
                }
            }
            edit.insert(page->page, *layer->layer, std::move(added));
        }
    }
}

}  // namespace xoj::edit
