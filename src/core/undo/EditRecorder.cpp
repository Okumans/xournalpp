#include "EditRecorder.h"

#include <algorithm>  // for clamp, find, max, min, stable_sort
#include <cstddef>    // for ptrdiff_t, size_t
#include <unordered_map>
#include <utility>  // for move

#include <glib.h>  // for g_warning

#include "model/Document.h"  // for Document
#include "model/XojPage.h"   // for XojPage
#include "util/Assert.h"     // for xoj_assert
#include "util/Range.h"      // for Range
#include "util/Util.h"       // for npos

/// One change and the way back. The document is locked while it is done or undone, and not when it is told
class EditRecorder::Operation {
public:
    virtual ~Operation() = default;
    virtual void redo() = 0;
    virtual void undo() = 0;
    virtual void tell() const = 0;
    virtual auto getPages() const -> std::vector<PageRef> = 0;
};

/// Elements are taken off a layer, then others, or the same ones, are put on one
class EditRecorder::ElementsOperation: public Operation {
public:
    struct Slot {
        Element* element;
        Element::Index pos;
        ElementPtr held;  ///< while the element is off the layer
    };
    /// Slots ordered by position
    struct Side {
        PageRef page;
        Layer* layer;
        std::vector<Slot> slots;
    };

    /// @param removed with the positions before the change
    /// @param added with those after it. If `moves`, these are the same elements
    ElementsOperation(Side removed, Side added, bool moves):
            removed(std::move(removed)), added(std::move(added)), moves(moves) {}

    void redo() override { play(this->removed, this->added); }
    void undo() override { play(this->added, this->removed); }

    void tell() const override {
        // All at once: a page has work with each call
        for (const Side* side: {&this->removed, &this->added}) {
            std::vector<const Element*> elements;
            Range range;
            elements.reserve(side->slots.size());
            for (const Slot& s: side->slots) {
                elements.push_back(s.element);
                range = range.unite(Range(s.element->getBoundingBox()));
            }
            if (!elements.empty() && !(this->moves && side == &this->added && getPages().size() == 1)) {
                side->page->fireElementsChanged(elements, range);
            }
        }
    }

    auto getPages() const -> std::vector<PageRef> override {
        return this->removed.page == this->added.page ? std::vector{this->added.page} :
                                                        std::vector{this->removed.page, this->added.page};
    }

    /// Whether an element which goes on top of this layer now can be part of this operation
    bool continuesWith(const Layer& layer) const {
        return this->removed.slots.empty() && !this->added.slots.empty() && this->added.layer == &layer &&
               this->added.slots.back().pos + 1 == static_cast<Element::Index>(layer.getElementsView().size());
    }
    void insertOnTop(ElementPtr element) {
        this->added.slots.push_back({element.get(), this->added.slots.back().pos + 1, nullptr});
        this->added.layer->addElement(std::move(element));
    }

private:
    void play(Side& from, Side& to) {
        takeOff(from);
        if (this->moves) {
            // The same objects go back, elsewhere
            std::unordered_map<const Element*, ElementPtr*> held;
            held.reserve(from.slots.size());
            for (Slot& s: from.slots) {
                held.emplace(s.element, &s.held);
            }
            for (Slot& s: to.slots) {
                s.held = std::move(*held.at(s.element));
            }
        }
        putOn(to);
    }

    static void takeOff(Side& side) {
        InsertionOrderRef places;
        places.reserve(side.slots.size());
        for (const Slot& s: side.slots) {
            places.emplace_back(s.element, s.pos);
        }
        // In the same order, without those which are not on the layer any more
        auto slot = side.slots.begin();
        for (auto& [e, pos]: side.layer->removeElementsAt(places)) {
            while (slot->element != e.get()) {
                ++slot;
            }
            slot->held = std::move(e);
        }
    }

    static void putOn(Side& side) {
        InsertionOrder order;
        order.reserve(side.slots.size());
        for (Slot& s: side.slots) {
            if (s.held) {
                order.emplace_back(std::move(s.held), s.pos);
            }
        }
        side.layer->insertElements(std::move(order));
    }

    Side removed;
    Side added;
    bool moves;
};

/// A layer comes, goes or takes another place on its page
class EditRecorder::LayerOperation: public Operation {
public:
    /// Not on the page
    static constexpr Layer::Index NOWHERE = npos;

    LayerOperation(PageRef page, Layer& layer, std::unique_ptr<Layer> held, Layer::Index from, Layer::Index to):
            page(std::move(page)),
            layer(layer),
            held(std::move(held)),
            from(from),
            to(to),
            visible(layer.isAnnotated()) {}

    void redo() override { put(this->to); }
    void undo() override { put(this->from); }

    void tell() const override {
        this->page->fireLayerListChanged();
        if (this->visible) {
            this->page->fireLayersLookChanged();
        }
    }

    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    void put(Layer::Index index) {
        if (!this->held) {
            this->page->removeLayer(&this->layer);
            this->held.reset(&this->layer);
        }
        if (index != NOWHERE) {
            this->page->insertLayer(this->held.release(), index);
        }
    }

    PageRef page;
    Layer& layer;
    std::unique_ptr<Layer> held;  ///< while it is not on the page
    Layer::Index from;
    Layer::Index to;
    bool visible;  ///< the page looks different without it
};

/// Another layer is in use
class EditRecorder::UseLayerOperation: public Operation {
public:
    UseLayerOperation(PageRef page, Layer::Index from, Layer::Index to): page(std::move(page)), from(from), to(to) {}

    void redo() override { this->page->setSelectedLayerId(this->to); }
    void undo() override { this->page->setSelectedLayerId(this->from); }
    void tell() const override { this->page->fireLayerInUseChanged(); }
    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    PageRef page;
    Layer::Index from;
    Layer::Index to;
};

EditRecorder::Log::Log() = default;
EditRecorder::Log::~Log() = default;
EditRecorder::Log::Log(Log&&) noexcept = default;
EditRecorder::Log& EditRecorder::Log::operator=(Log&&) noexcept = default;

void EditRecorder::Log::undo() {
    for (auto o = this->operations.rbegin(); o != this->operations.rend(); ++o) {
        (*o)->undo();
    }
}

void EditRecorder::Log::redo() {
    for (const auto& o: this->operations) {
        o->redo();
    }
}

void EditRecorder::Log::tell() const {
    for (const auto& o: this->operations) {
        o->tell();
    }
    for (const PageRef& page: this->wholePages) {
        page->firePageChanged();
    }
}

/// The undo step of everything a recorder noted
class EditRecorder::Step: public UndoAction {
public:
    Step(Document& doc, Log log, std::string text):
            UndoAction("EditUndoAction"), doc(doc), log(std::move(log)), text(std::move(text)) {
        this->page = this->log.operations.front()->getPages().front();
    }

    bool undo(Control*) override {
        {
            std::lock_guard lock(this->doc);
            this->log.undo();
        }
        this->log.tell();
        this->undone = true;
        return true;
    }

    bool redo(Control*) override {
        {
            std::lock_guard lock(this->doc);
            this->log.redo();
        }
        this->log.tell();
        this->undone = false;
        return true;
    }

    std::string getText() override { return this->text; }

    std::vector<PageRef> getPages() override {
        std::vector<PageRef> pages;
        for (const auto& o: this->log.operations) {
            for (const PageRef& p: o->getPages()) {
                if (std::find(pages.begin(), pages.end(), p) == pages.end()) {
                    pages.push_back(p);
                }
            }
        }
        return pages;
    }

private:
    Document& doc;
    Log log;
    std::string text;
};

EditRecorder::EditRecorder(Document& doc): doc(&doc) {}
EditRecorder::~EditRecorder() = default;
EditRecorder::EditRecorder(EditRecorder&&) noexcept = default;
EditRecorder& EditRecorder::operator=(EditRecorder&&) noexcept = default;

EditRecorder::Together::Together(EditRecorder& recorder): recorder(recorder), lock(*recorder.doc) {
    xoj_assert(!recorder.together);
    recorder.together = true;
}
EditRecorder::Together::~Together() { this->recorder.together = false; }

auto EditRecorder::lockUnlessTogether() -> std::unique_lock<Document> {
    return this->together ? std::unique_lock<Document>() : std::unique_lock<Document>(*this->doc);
}

void EditRecorder::apply(std::unique_ptr<Operation> operation) {
    const auto lock = lockUnlessTogether();
    operation->redo();
    this->log.operations.push_back(std::move(operation));
}

Element* EditRecorder::insert(const PageRef& page, Layer& layer, ElementPtr element, Element::Index pos) {
    xoj_assert(element);
    Element* raw = element.get();
    if (pos == ON_TOP && !this->log.operations.empty()) {
        // One after the other: undone in one pass
        auto* last = dynamic_cast<ElementsOperation*>(this->log.operations.back().get());
        if (last && last->continuesWith(layer)) {
            const auto lock = lockUnlessTogether();
            last->insertOnTop(std::move(element));
            return raw;
        }
    }
    InsertionOrder one;
    one.emplace_back(std::move(element), pos);
    insert(page, layer, std::move(one));
    return raw;
}

/// Makes the positions those which the elements really get in a list which has `size` elements without them
template <class Order>
static void settlePositions(Order& elements, size_t size) {
    std::stable_sort(elements.begin(), elements.end());
    auto highest = static_cast<Element::Index>(size + elements.size());
    for (size_t i = elements.size(); i-- > 0;) {
        auto& pos = elements[i].pos;
        pos = std::max(std::min(pos, highest - 1), static_cast<Element::Index>(i));
        highest = pos;
    }
}

void EditRecorder::insert(const PageRef& page, Layer& layer, InsertionOrder elements) {
    if (elements.empty()) {
        return;
    }
    settlePositions(elements, layer.getElementsView().size());
    ElementsOperation::Side added{page, &layer, {}};
    added.slots.reserve(elements.size());
    for (auto& [e, pos]: elements) {
        Element* raw = e.get();
        added.slots.push_back({raw, pos, std::move(e)});
    }
    apply(std::make_unique<ElementsOperation>(ElementsOperation::Side{page, &layer, {}}, std::move(added), false));
}

void EditRecorder::remove(const PageRef& page, Layer& layer, std::span<const Element* const> elements) {
    std::vector<Replacement> replacements;
    replacements.reserve(elements.size());
    for (const Element* e: elements) {
        replacements.push_back({e, {}});
    }
    replace(page, layer, std::move(replacements));
}

void EditRecorder::replace(const PageRef& page, Layer& layer, std::vector<Replacement> replacements) {
    if (replacements.empty()) {
        return;
    }
    std::unordered_map<const Element*, size_t> wanted;
    wanted.reserve(replacements.size());
    for (size_t i = 0; i < replacements.size(); ++i) {
        wanted.emplace(replacements[i].old, i);
    }

    ElementsOperation::Side removed{page, &layer, {}};
    ElementsOperation::Side added{page, &layer, {}};
    // Bottom to top, so that both lists come out ordered
    std::ptrdiff_t shift = 0;  // how much the replacements below have moved what follows
    const auto& elements = layer.getElements();
    for (size_t i = 0; i < elements.size() && !wanted.empty(); ++i) {
        const auto it = wanted.find(elements[i].get());
        if (it == wanted.end()) {
            continue;
        }
        removed.slots.push_back({elements[i].get(), static_cast<Element::Index>(i), nullptr});
        std::ptrdiff_t pos = static_cast<std::ptrdiff_t>(i) + shift;
        if (replacements[it->second].identity == Identity::SAME) {
            xoj_assert(replacements[it->second].by.size() == 1);
            replacements[it->second].by.front()->takeIdOf(*elements[i]);
        }
        for (ElementPtr& e: replacements[it->second].by) {
            Element* raw = e.get();
            added.slots.push_back({raw, static_cast<Element::Index>(pos++), std::move(e)});
        }
        shift += static_cast<std::ptrdiff_t>(replacements[it->second].by.size()) - 1;
        wanted.erase(it);
    }
    if (!wanted.empty()) {
        g_warning("Could not remove %zu elements from a layer, they are not on it", wanted.size());
    }
    apply(std::make_unique<ElementsOperation>(std::move(removed), std::move(added), false));
}

void EditRecorder::replace(const PageRef& page, Layer& layer, const Element* old, ElementPtr by, Identity identity) {
    std::vector<Replacement> one(1);
    one.front().old = old;
    one.front().by.push_back(std::move(by));
    one.front().identity = identity;
    replace(page, layer, std::move(one));
}

void EditRecorder::move(const PageRef& page, Layer& layer, const PageRef& targetPage, Layer& target,
                        const InsertionOrderRef& places) {
    std::unordered_map<const Element*, Element::Index> wanted;
    wanted.reserve(places.size());
    for (const auto& [e, pos]: places) {
        wanted.emplace(e, pos);
    }
    ElementsOperation::Side from{page, &layer, {}};
    const auto& elements = layer.getElements();
    for (size_t i = 0; i < elements.size(); ++i) {
        if (wanted.contains(elements[i].get())) {
            from.slots.push_back({elements[i].get(), static_cast<Element::Index>(i), nullptr});
        }
    }
    if (from.slots.size() != wanted.size()) {
        g_warning("Could not move %zu elements of a layer, they are not on it", wanted.size() - from.slots.size());
    }
    // As given, so that those with the same position keep the order they are named in
    std::unordered_map<const Element*, Element*> found;
    found.reserve(from.slots.size());
    for (const auto& s: from.slots) {
        found.emplace(s.element, s.element);
    }
    InsertionOrderRef order;
    order.reserve(from.slots.size());
    for (const auto& place: places) {
        if (found.contains(place.e)) {
            order.push_back(place);
        }
    }
    settlePositions(order, target.getElementsView().size() - (&layer == &target ? order.size() : 0));

    ElementsOperation::Side to{targetPage, &target, {}};
    to.slots.reserve(order.size());
    bool changes = &layer != &target;
    for (size_t i = 0; i < order.size(); ++i) {
        to.slots.push_back({found.at(order[i].e), order[i].pos, nullptr});
        changes = changes || from.slots[i].element != to.slots[i].element || from.slots[i].pos != to.slots[i].pos;
    }
    if (changes && !to.slots.empty()) {
        apply(std::make_unique<ElementsOperation>(std::move(from), std::move(to), true));
    }
}

/// The place of a layer on its page
static auto indexOnPage(const PageRef& page, const Layer& layer) -> Layer::Index {
    const auto& layers = page->getLayers();
    const auto it = std::find(layers.begin(), layers.end(), &layer);
    xoj_assert(it != layers.end());
    return static_cast<Layer::Index>(it - layers.begin());
}

Layer* EditRecorder::insertLayer(const PageRef& page, std::unique_ptr<Layer> layer, Layer::Index index) {
    Layer* raw = layer.get();
    index = std::min(index, page->getLayerCount());
    apply(std::make_unique<LayerOperation>(page, *raw, std::move(layer), LayerOperation::NOWHERE, index));
    return raw;
}

void EditRecorder::removeLayer(const PageRef& page, Layer& layer) {
    const Layer::Index index = indexOnPage(page, layer);
    if (page->getLayerCount() == 1) {
        // Before the page makes one itself, which nobody would keep: steps which draw on it will refer to it
        insertLayer(page, std::make_unique<Layer>(), index + 1);
    }
    apply(std::make_unique<LayerOperation>(page, layer, nullptr, index, LayerOperation::NOWHERE));
}

void EditRecorder::moveLayer(const PageRef& page, Layer& layer, Layer::Index newIndex) {
    const Layer::Index index = indexOnPage(page, layer);
    newIndex = std::min(newIndex, page->getLayerCount() - 1);
    if (newIndex != index) {
        apply(std::make_unique<LayerOperation>(page, layer, nullptr, index, newIndex));
    }
}

void EditRecorder::useLayer(const PageRef& page, Layer::Index id) {
    if (const Layer::Index before = page->getSelectedLayerId(); before != id) {
        apply(std::make_unique<UseLayerOperation>(page, before, id));
    }
}

void EditRecorder::changesWholePage(const PageRef& page) { this->log.wholePages.push_back(page); }

void EditRecorder::tell() const { this->log.tell(); }

void EditRecorder::rollback() {
    xoj_assert(!this->together);
    {
        std::lock_guard lock(*this->doc);
        this->log.undo();
    }
    this->log.tell();
    this->log = {};
}

void EditRecorder::takeBack() {
    const auto lock = lockUnlessTogether();
    this->log.undo();
    this->log = {};
}

UndoActionPtr EditRecorder::finish(std::string text) {
    if (this->log.operations.empty()) {
        this->log = {};
        return nullptr;
    }
    auto step = std::make_unique<Step>(*this->doc, std::move(this->log), std::move(text));
    this->log = {};
    return step;
}
