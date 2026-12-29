#include "EditRecorder.h"

#include <algorithm>  // for any_of, find, max, min, move, stable_sort
#include <cstddef>    // for ptrdiff_t, size_t
#include <functional>  // for function
#include <iterator>   // for back_inserter
#include <unordered_map>
#include <unordered_set>
#include <utility>  // for exchange, move, pair, swap

#include <glib.h>  // for g_warning

#include "control/Control.h"               // for Control
#include "control/pages/PageController.h"  // for PageController
#include "model/Document.h"                // for Document, PagePlace
#include "model/DocumentHandler.h"         // for DocumentHandler
#include "model/Shape.h"                   // for Shape
#include "model/XojPage.h"                 // for XojPage
#include "util/Assert.h"                   // for xoj_assert
#include "util/Range.h"                    // for Range
#include "util/Util.h"                     // for npos

/// One change and the way back. The document is locked while it is done or undone, and not when it is told
class EditRecorder::Operation {
public:
    virtual ~Operation() = default;
    /// What it has to know of the document before it is changed again. Not locked: drawing threads need not wait for it
    virtual void prepare() {}
    virtual void redo(const DocumentWrite& write) = 0;
    virtual void undo(const DocumentWrite& write) = 0;
    virtual void tell() const = 0;
    /// What `tell` cannot wait for: the others name pages by their numbers. Told in the order the operations were done
    /// or undone, and to nobody who was not told of it before
    virtual void tellPageList() {}
    virtual auto changesPageList() const -> bool { return false; }
    /// Of the pages which it has just brought into the document, the one to show. nullptr if there is none
    virtual auto getNewPage() const -> PageRef { return nullptr; }
    /// Whether an element is among them which arrows are bound to, or such an arrow
    virtual auto concernsArrows() const -> bool { return false; }
    /// The pages which look different, or came or went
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
        Range shown{};  ///< the area which they covered before the last undo or redo, if they were there
    };

    /// @param removed with the positions before the change
    /// @param added with those after it. If `moves`, these are the same elements
    ElementsOperation(Side removed, Side added, bool moves):
            removed(std::move(removed)), added(std::move(added)), moves(moves) {}

    void prepare() override {
        for (Side* side: {&this->removed, &this->added}) {
            side->shown = {};
            for (const Slot& s: side->slots) {
                if (!s.held) {
                    side->shown = side->shown.unite(Range(s.element->getBoundingBox()));
                }
            }
        }
    }

    void redo(const DocumentWrite& write) override { play(write, this->removed, this->added); }
    void undo(const DocumentWrite& write) override { play(write, this->added, this->removed); }

    void tell() const override {
        // All at once: a page has work with each call
        for (const Side* side: {&this->removed, &this->added}) {
            std::vector<const Element*> elements;
            // Where they are, and where they were: other parts of the same step may have moved them since
            Range range = side->shown;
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

    auto concernsArrows() const -> bool override {
        const auto concerns = [](const Slot& s) { return xoj::undo::concernsBoundArrows(*s.element); };
        return std::any_of(this->removed.slots.begin(), this->removed.slots.end(), concerns) ||
               std::any_of(this->added.slots.begin(), this->added.slots.end(), concerns);
    }

    /// Whether an element which goes on top of this layer now can be part of this operation
    bool continuesWith(const Layer& layer) const {
        return this->removed.slots.empty() && !this->added.slots.empty() && this->added.layer == &layer &&
               this->added.slots.back().pos + 1 == static_cast<Element::Index>(layer.getElementsView().size());
    }
    void insertOnTop(const DocumentWrite& write, ElementPtr element) {
        this->added.slots.push_back({element.get(), this->added.slots.back().pos + 1, nullptr});
        this->added.layer->addElement(write, std::move(element));
    }

private:
    void play(const DocumentWrite& write, Side& from, Side& to) {
        takeOff(write, from);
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
        putOn(write, to);
    }

    static void takeOff(const DocumentWrite& write, Side& side) {
        InsertionOrderRef places;
        places.reserve(side.slots.size());
        for (const Slot& s: side.slots) {
            places.emplace_back(s.element, s.pos);
        }
        // In the same order, without those which are not on the layer any more
        auto slot = side.slots.begin();
        for (auto& [e, pos]: side.layer->removeElementsAt(write, places)) {
            while (slot->element != e.get()) {
                ++slot;
            }
            slot->held = std::move(e);
        }
    }

    static void putOn(const DocumentWrite& write, Side& side) {
        InsertionOrder order;
        order.reserve(side.slots.size());
        for (Slot& s: side.slots) {
            if (s.held) {
                order.emplace_back(std::move(s.held), s.pos);
            }
        }
        side.layer->insertElements(write, std::move(order));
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

    void redo(const DocumentWrite& write) override { put(write, this->to); }
    void undo(const DocumentWrite& write) override { put(write, this->from); }

    void tell() const override {
        this->page->fireLayerListChanged();
        if (this->visible) {
            this->page->fireLayersLookChanged();
        }
    }

    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    void put(const DocumentWrite& write, Layer::Index index) {
        if (!this->held) {
            this->page->removeLayer(write, &this->layer);
            this->held.reset(&this->layer);
        }
        if (index != NOWHERE) {
            this->page->insertLayer(write, this->held.release(), index);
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

    void redo(const DocumentWrite& write) override { this->page->setSelectedLayerId(write, this->to); }
    void undo(const DocumentWrite& write) override { this->page->setSelectedLayerId(write, this->from); }
    void tell() const override { this->page->fireLayerInUseChanged(); }
    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    PageRef page;
    Layer::Index from;
    Layer::Index to;
};

/**
 * Bound arrows have followed. Undo could mostly find their places from their elements again, but not that of an end
 * which had none before: the element was on another layer, and the end waited where it was. So their points are kept.
 */
class EditRecorder::ArrowsOperation: public Operation {
public:
    ArrowsOperation(PageRef page, xoj::shape::OldPoints points): page(std::move(page)), points(std::move(points)) {}

    void redo(const DocumentWrite&) override { swap(); }
    void undo(const DocumentWrite&) override { swap(); }
    /// Only for undo and redo: of the first time, the one who made the change tells (movedArrows)
    void tell() const override {
        if (Range range = this->changed; range.isValid()) {
            this->page->fireRangeChanged(range);
        }
    }
    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    void swap() {
        this->changed = Range();
        for (auto& [arrow, others]: this->points) {
            this->changed = this->changed.unite(Range(arrow->getBoundingBox()));
            auto now = arrow->getPoints();
            arrow->setPoints(std::exchange(others, std::move(now)));
            this->changed = this->changed.unite(Range(arrow->getBoundingBox()));
        }
    }

    PageRef page;
    xoj::shape::OldPoints points;  ///< those which the arrows do not have now
    Range changed;
};

/// Pages come into the document or leave it
class EditRecorder::PagesOperation: public Operation {
public:
    /// @param places in ascending order, in the list which has these pages
    PagesOperation(Document& doc, std::vector<PagePlace> places, bool inserts):
            doc(doc), places(std::move(places)), inserts(inserts), present(!inserts), told(!inserts) {}

    void redo(const DocumentWrite& write) override { put(write, this->inserts); }
    void undo(const DocumentWrite& write) override { put(write, !this->inserts); }

    void tell() const override {}
    void tellPageList() override {
        DocumentHandler* events = this->doc.getHandler();
        if (std::exchange(this->told, this->present) == this->present || !events) {
            return;
        }
        // Each number is the one of the moment: of the pages after it, none is there yet, or any more
        if (this->present) {
            for (const PagePlace& p: this->places) {
                events->firePageInserted(p.number, p.page);
            }
        } else {
            for (auto p = this->places.rbegin(); p != this->places.rend(); ++p) {
                events->firePageDeleted(p->number);
            }
        }
    }
    auto changesPageList() const -> bool override { return true; }
    auto getNewPage() const -> PageRef override { return this->present ? this->places.back().page : nullptr; }

    auto getPages() const -> std::vector<PageRef> override {
        std::vector<PageRef> pages;
        pages.reserve(this->places.size());
        for (const PagePlace& p: this->places) {
            pages.push_back(p.page);
        }
        return pages;
    }

private:
    void put(const DocumentWrite& write, bool intoDocument) {
        intoDocument ? this->doc.insertPages(write, this->places) : this->doc.deletePages(write, this->places);
        this->present = intoDocument;
    }

    Document& doc;
    std::vector<PagePlace> places;
    bool inserts;
    bool present;  ///< they are in the document now
    bool told;     ///< the listeners believe that they are
};

/// Pages get another place
class EditRecorder::MovePagesOperation: public Operation {
public:
    using Moves = std::vector<std::pair<size_t, size_t>>;

    /// @param moves from which number to which, one page after the other
    MovePagesOperation(Document& doc, Moves moves): doc(doc), forward(std::move(moves)) {
        this->back.reserve(this->forward.size());
        for (auto m = this->forward.rbegin(); m != this->forward.rend(); ++m) {
            this->back.emplace_back(m->second, m->first);
        }
    }

    void redo(const DocumentWrite& write) override { move(write, true); }
    void undo(const DocumentWrite& write) override { move(write, false); }

    void tell() const override {}
    void tellPageList() override {
        DocumentHandler* events = this->doc.getHandler();
        if (std::exchange(this->told, this->moved) == this->moved || !events) {
            return;
        }
        for (const auto& [from, to]: this->moved ? this->forward : this->back) {
            events->firePageMoved(from, to);
        }
    }
    auto changesPageList() const -> bool override { return true; }

    /// None: they look as before
    auto getPages() const -> std::vector<PageRef> override { return {}; }

private:
    void move(const DocumentWrite& write, bool there) {
        this->doc.movePages(write, there ? this->forward : this->back);
        this->moved = there;
    }

    Document& doc;
    Moves forward;
    Moves back;
    bool moved = false;
    bool told = false;
};

static auto sizeOf(const XojPage& page) -> xoj::PageSize { return {page.getWidth(), page.getHeight()}; }

/// A page gets another background, another size or both
class EditRecorder::PaperOperation: public Operation {
public:
    PaperOperation(Document& doc, PageRef page, PageBackground background, xoj::PageSize size):
            doc(doc),
            page(std::move(page)),
            otherBackground(std::move(background)),
            otherSize(size),
            resizes(size != sizeOf(*this->page)) {}

    void redo(const DocumentWrite& write) override { exchange(write); }
    void undo(const DocumentWrite& write) override { exchange(write); }

    void tell() const override {
        DocumentHandler* events = this->doc.getHandler();
        const size_t number = this->doc.indexOf(this->page);
        if (!events || number == npos) {
            return;
        }
        this->resizes ? events->firePageSizeChanged(number) : events->firePageChanged(number);
    }

    auto getPages() const -> std::vector<PageRef> override { return {this->page}; }

private:
    void exchange(const DocumentWrite& write) {
        PageBackground background = this->page->getBackground();
        const xoj::PageSize size = sizeOf(*this->page);
        this->page->setBackground(write, std::exchange(this->otherBackground, std::move(background)));
        this->page->setSize(write, this->otherSize.width, this->otherSize.height);
        this->otherSize = size;
    }

    Document& doc;
    PageRef page;
    PageBackground otherBackground;  ///< the one which the page does not have now
    xoj::PageSize otherSize;
    bool resizes;
};

/// A page, a layer or the document gets other extras. Nothing looks different
class EditRecorder::ExtrasOperation: public Operation {
public:
    /// Gives the thing these and returns those which it had
    using Exchange = std::function<xoj::Extras(const DocumentWrite&, xoj::Extras)>;

    /// @param page nullptr for the document
    ExtrasOperation(PageRef page, xoj::Extras extras, Exchange exchange):
            page(std::move(page)), other(std::move(extras)), exchange(std::move(exchange)) {}

    void redo(const DocumentWrite& write) override { this->other = this->exchange(write, std::move(this->other)); }
    void undo(const DocumentWrite& write) override { redo(write); }
    void tell() const override {}
    auto getPages() const -> std::vector<PageRef> override {
        return this->page ? std::vector{this->page} : std::vector<PageRef>{};
    }

private:
    PageRef page;
    xoj::Extras other;  ///< those which it does not have now
    Exchange exchange;
};

EditRecorder::Log::Log() = default;
EditRecorder::Log::~Log() = default;
EditRecorder::Log::Log(Log&&) noexcept = default;
EditRecorder::Log& EditRecorder::Log::operator=(Log&&) noexcept = default;

void EditRecorder::Log::prepare() {
    for (const auto& o: this->operations) {
        o->prepare();
    }
}

void EditRecorder::Log::undo(const DocumentWrite& write) {
    for (auto o = this->operations.rbegin(); o != this->operations.rend(); ++o) {
        (*o)->undo(write);
    }
    this->undone = true;
}

void EditRecorder::Log::redo(const DocumentWrite& write) {
    for (const auto& o: this->operations) {
        o->redo(write);
    }
    this->undone = false;
}

void EditRecorder::Log::tellPageList() {
    if (this->undone) {
        for (auto o = this->operations.rbegin(); o != this->operations.rend(); ++o) {
            (*o)->tellPageList();
        }
    } else {
        for (const auto& o: this->operations) {
            o->tellPageList();
        }
    }
}

void EditRecorder::Log::tell(const Document& doc) {
    if (DocumentHandler* events = doc.getHandler(); events && changesPageList()) {
        events->announceTogether([this] { tellPageList(); });
    }
    for (const auto& o: this->operations) {
        o->tell();
    }
    for (const PageRef& page: this->wholePages) {
        page->firePageChanged();
    }
}

bool EditRecorder::Log::changesPageList() const {
    return std::any_of(this->operations.begin(), this->operations.end(),
                       [](const auto& o) { return o->changesPageList(); });
}

PageRef EditRecorder::Log::getNewPage() const {
    PageRef page;
    for (const auto& o: this->operations) {
        if (PageRef p = o->getNewPage()) {
            page = std::move(p);
        }
    }
    return page;
}

/// The undo step of everything a recorder noted
class EditRecorder::Step: public UndoAction {
public:
    Step(Document& doc, Log log, std::string text):
            UndoAction("EditUndoAction"), doc(doc), log(std::move(log)), text(std::move(text)) {}

    void prepare(Control* control) override {
        this->log.prepare();
        // Its number may be another one afterwards
        this->leadsToPage = control && this->log.changesPageList();
        this->current = this->leadsToPage ? control->getCurrentPage() : nullptr;
    }
    bool takeBack(const DocumentWrite& write) override {
        this->log.undo(write);
        return true;
    }
    bool repeat(const DocumentWrite& write) override {
        this->log.redo(write);
        return true;
    }
    void tell(Control* control) override {
        this->log.tell(this->doc);
        if (std::exchange(this->leadsToPage, false)) {
            const PageRef page = this->log.getNewPage();
            control->getPageController().showAfterUndoRedo(page ? page : this->current);
            this->current = nullptr;
        }
    }

    std::string getText() override { return this->text; }

    std::vector<PageRef> getPages() override {
        std::vector<PageRef> pages;
        std::unordered_set<const XojPage*> seen;
        for (const auto& o: this->log.operations) {
            for (PageRef& p: o->getPages()) {
                if (seen.insert(p.get()).second) {
                    pages.push_back(std::move(p));
                }
            }
        }
        return pages;
    }

private:
    Document& doc;
    Log log;
    std::string text;
    bool leadsToPage = false;  ///< The step which runs changes the list of pages, in a window
    PageRef current;           ///< The page which the user saw before it
};

EditRecorder::EditRecorder(Document& doc, Arrows arrows): doc(&doc), arrows(arrows) {}
EditRecorder::~EditRecorder() = default;
EditRecorder::EditRecorder(EditRecorder&&) noexcept = default;
EditRecorder& EditRecorder::operator=(EditRecorder&&) noexcept = default;

EditRecorder::Together::Together(EditRecorder& recorder): recorder(recorder), write(*recorder.doc) {
    xoj_assert(!recorder.together);
    recorder.together = this;
}
EditRecorder::Together::~Together() {
    this->recorder.letArrowsFollow(this->write);
    this->recorder.together = nullptr;
}

template <class Change>
void EditRecorder::locked(Change&& change) {
    if (this->together) {
        change(this->together->getWrite());
        return;
    }
    const DocumentWrite write(*this->doc);
    change(write);
    letArrowsFollow(write);
}

void EditRecorder::noteArrows(const Operation& operation) {
    if (this->arrows != Arrows::FOLLOW || !operation.concernsArrows()) {
        return;
    }
    for (PageRef& page: operation.getPages()) {
        if (std::find(this->arrowPages.begin(), this->arrowPages.end(), page) == this->arrowPages.end()) {
            this->arrowPages.push_back(std::move(page));
        }
    }
}

void EditRecorder::letArrowsFollow(const DocumentWrite& write) {
    if (this->arrowPages.empty()) {
        return;
    }
    for (const PageRef& page: std::exchange(this->arrowPages, {})) {
        xoj::shape::OldPoints old;
        auto moved = xoj::undo::rerouteBoundArrows(write, {page}, &old);
        std::move(moved.begin(), moved.end(), std::back_inserter(this->movedArrows));
        if (!old.empty()) {
            this->log.operations.push_back(std::make_unique<ArrowsOperation>(page, std::move(old)));
        }
    }
}

void EditRecorder::apply(std::unique_ptr<Operation> operation) {
    noteArrows(*operation);
    locked([&](const DocumentWrite& write) {
        operation->redo(write);
        // Before the arrows follow, which is noted after it
        this->log.operations.push_back(std::move(operation));
    });
}

Element* EditRecorder::insert(const PageRef& page, Layer& layer, ElementPtr element, Element::Index pos) {
    xoj_assert(element);
    Element* raw = element.get();
    if (pos == ON_TOP && !this->log.operations.empty()) {
        // One after the other: undone in one pass
        auto* last = dynamic_cast<ElementsOperation*>(this->log.operations.back().get());
        if (last && last->continuesWith(layer) && !xoj::undo::concernsBoundArrows(*element)) {
            locked([&](const DocumentWrite& write) { last->insertOnTop(write, std::move(element)); });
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
    ElementsOperation::Side added{page, &layer, {}, {}};
    added.slots.reserve(elements.size());
    for (auto& [e, pos]: elements) {
        Element* raw = e.get();
        added.slots.push_back({raw, pos, std::move(e)});
    }
    apply(std::make_unique<ElementsOperation>(ElementsOperation::Side{page, &layer, {}, {}}, std::move(added), false));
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

    ElementsOperation::Side removed{page, &layer, {}, {}};
    ElementsOperation::Side added{page, &layer, {}, {}};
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
    ElementsOperation::Side from{page, &layer, {}, {}};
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

    ElementsOperation::Side to{targetPage, &target, {}, {}};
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

/// The places of those of the pages which are in the document, in ascending order
static auto placesOf(const Document& doc, const std::vector<PageRef>& pages) -> std::vector<PagePlace> {
    const std::unordered_set<PageRef> wanted(pages.begin(), pages.end());
    std::vector<PagePlace> places;
    places.reserve(wanted.size());
    for (size_t i = 0; i < doc.getPageCount() && places.size() < wanted.size(); ++i) {
        if (PageRef page = doc.getPage(i); wanted.contains(page)) {
            places.push_back({i, std::move(page)});
        }
    }
    if (places.size() != wanted.size()) {
        g_warning("%zu pages are not in the document", wanted.size() - places.size());
    }
    return places;
}

void EditRecorder::insertPages(const std::vector<PageRef>& pages, size_t number) {
    if (pages.empty()) {
        return;
    }
    number = std::min(number, this->doc->getPageCount());
    std::vector<PagePlace> places;
    places.reserve(pages.size());
    for (const PageRef& page: pages) {
        places.push_back({number++, page});
    }
    apply(std::make_unique<PagesOperation>(*this->doc, std::move(places), true));
}

void EditRecorder::removePages(const std::vector<PageRef>& pages) {
    if (auto places = placesOf(*this->doc, pages); !places.empty()) {
        apply(std::make_unique<PagesOperation>(*this->doc, std::move(places), false));
    }
}

void EditRecorder::movePages(const std::vector<PageRef>& pages, size_t before) {
    const std::vector<PagePlace> places = placesOf(*this->doc, pages);
    before = std::min(before, this->doc->getPageCount());
    const auto split = std::find_if(places.begin(), places.end(), [&](const auto& p) { return p.number >= before; });
    MovePagesOperation::Moves moves;
    moves.reserve(places.size());
    const auto move = [&moves](size_t from, size_t to) {
        if (from != to) {
            moves.emplace_back(from, to);
        }
    };
    // Those in front of the new place go there from the last to the first, those behind it from the first to the last:
    // none of them changes the number of one which still has to move
    size_t to = before;
    for (auto p = split; p != places.begin();) {
        move((--p)->number, --to);
    }
    to = before;
    for (auto p = split; p != places.end(); ++p) {
        move(p->number, to++);
    }
    if (!moves.empty()) {
        apply(std::make_unique<MovePagesOperation>(*this->doc, std::move(moves)));
    }
}

void EditRecorder::setPageSize(const PageRef& page, xoj::PageSize size) {
    setBackground(page, page->getBackground(), size);
}

void EditRecorder::setBackground(const PageRef& page, PageBackground background) {
    setBackground(page, std::move(background), sizeOf(*page));
}

void EditRecorder::setBackground(const PageRef& page, PageBackground background, xoj::PageSize size) {
    if (background != page->getBackground() || size != sizeOf(*page)) {
        apply(std::make_unique<PaperOperation>(*this->doc, page, std::move(background), size));
    }
}

void EditRecorder::setExtras(const PageRef& page, xoj::Extras extras) {
    if (extras != page->getExtras()) {
        apply(std::make_unique<ExtrasOperation>(page, std::move(extras),
                                                [page](const DocumentWrite& write, xoj::Extras value) {
                                                    xoj::Extras before = page->getExtras();
                                                    page->setExtras(write, std::move(value));
                                                    return before;
                                                }));
    }
}

void EditRecorder::setExtras(const PageRef& page, Layer& layer, xoj::Extras extras) {
    if (extras != layer.getExtras()) {
        apply(std::make_unique<ExtrasOperation>(page, std::move(extras),
                                                [&layer](const DocumentWrite& write, xoj::Extras value) {
                                                    xoj::Extras before = layer.getExtras();
                                                    layer.setExtras(write, std::move(value));
                                                    return before;
                                                }));
    }
}

void EditRecorder::setDocumentExtras(xoj::Extras extras) {
    if (extras != this->doc->getExtras()) {
        apply(std::make_unique<ExtrasOperation>(nullptr, std::move(extras),
                                                [doc = this->doc](const DocumentWrite& write, xoj::Extras value) {
                                                    xoj::Extras before = doc->getExtras();
                                                    doc->setExtras(write, std::move(value));
                                                    return before;
                                                }));
    }
}

void EditRecorder::changesWholePage(const PageRef& page) { this->log.wholePages.push_back(page); }

void EditRecorder::tell() { this->log.tell(*this->doc); }

void EditRecorder::rollback() {
    xoj_assert(!this->together);
    for (const auto& o: this->log.operations) {
        noteArrows(*o);
    }
    locked([this](const DocumentWrite& write) { this->log.undo(write); });
    this->log.tell(*this->doc);
    xoj::undo::tell(takeMovedArrows());
    this->log = {};
}

void EditRecorder::takeBack() {
    for (const auto& o: this->log.operations) {
        noteArrows(*o);
    }
    locked([this](const DocumentWrite& write) { this->log.undo(write); });
    this->log = {};
}

UndoActionPtr EditRecorder::finish(std::string text) {
    xoj_assert(!this->together);
    xoj::undo::tell(takeMovedArrows());
    if (this->log.operations.empty()) {
        this->log = {};
        return nullptr;
    }
    auto step = std::make_unique<Step>(*this->doc, std::move(this->log), std::move(text));
    this->log = {};
    return step;
}
