#include "EditRecorder.h"

#include <algorithm>  // for clamp, count_if, find, min, remove
#include <memory>     // for make_unique
#include <mutex>      // for lock_guard
#include <unordered_map>
#include <unordered_set>
#include <utility>  // for move

#include <glib.h>  // for g_warning

#include "model/Document.h"  // for Document
#include "model/Layer.h"     // for Layer
#include "model/XojPage.h"   // for XojPage
#include "util/Assert.h"     // for xoj_assert

/// The undo step of everything a recorder noted
class EditRecorder::Step: public UndoAction {
public:
    Step(Document& doc, Log log, std::string text):
            UndoAction("EditUndoAction"), doc(doc), log(std::move(log)), text(std::move(text)) {
        this->page = this->log.changes.front().page;
    }

    bool undo(Control*) override {
        revert(this->doc, this->log);
        tell(this->log);
        this->undone = true;
        return true;
    }

    bool redo(Control*) override {
        reapply(this->doc, this->log);
        tell(this->log);
        this->undone = false;
        return true;
    }

    std::string getText() override { return this->text; }

    std::vector<PageRef> getPages() override {
        std::vector<PageRef> pages;
        for (const Change& c: this->log.changes) {
            if (std::find(pages.begin(), pages.end(), c.page) == pages.end()) {
                pages.push_back(c.page);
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

void EditRecorder::takeOff(Layer& layer, std::vector<Slot>& slots) {
    auto& elements = layer.getElements();
    size_t first = elements.size();
    for (Slot& s: slots) {
        auto pos = static_cast<size_t>(s.pos);
        if (pos >= elements.size() || elements[pos].get() != s.element) {
            // Not where it was: something else changed the layer since
            const auto found = layer.indexOf(s.element);
            if (found == Element::InvalidIndex) {
                g_warning("Could not remove element from layer, it's not on the layer!");
                continue;
            }
            pos = static_cast<size_t>(found);
        }
        s.held = std::move(elements[pos]);
        first = std::min(first, pos);
    }
    elements.erase(std::remove(elements.begin() + static_cast<std::ptrdiff_t>(first), elements.end(), nullptr),
                   elements.end());
}

void EditRecorder::putOn(Layer& layer, std::vector<Slot>& slots) {
    auto& elements = layer.getElements();
    size_t left = static_cast<size_t>(std::count_if(slots.begin(), slots.end(), [](auto& s) { return !!s.held; }));
    size_t src = elements.size();
    elements.resize(src + left);
    // From the top down, so that only what lies above the lowest new element moves, and each only once
    auto slot = slots.rbegin();
    for (size_t dst = elements.size(); left > 0; --dst) {
        while (!slot->held) {
            ++slot;
        }
        if (static_cast<size_t>(slot->pos) >= dst - 1 || src == 0) {
            elements[dst - 1] = std::move(slot->held);
            ++slot;
            --left;
        } else {
            elements[dst - 1] = std::move(elements[--src]);
        }
    }
}

void EditRecorder::play(const Change& change, std::vector<Slot>& from, std::vector<Slot>& to) {
    takeOff(*change.layer, from);
    if (change.moves) {
        // The same objects go back, elsewhere
        std::unordered_map<const Element*, ElementPtr*> held;
        for (Slot& s: from) {
            held.emplace(s.element, &s.held);
        }
        for (Slot& s: to) {
            s.held = std::move(*held.at(s.element));
        }
    }
    putOn(*change.layer, to);
}

void EditRecorder::apply(Change change) {
    {
        std::lock_guard lock(*this->doc);
        play(change, change.removed, change.added);
    }
    this->log.changes.push_back(std::move(change));
}

Element* EditRecorder::insert(const PageRef& page, Layer& layer, ElementPtr element, Element::Index pos) {
    xoj_assert(element);
    Element* raw = element.get();
    const auto size = static_cast<Element::Index>(layer.getElementsView().size());
    std::vector<Slot> added;
    added.push_back({raw, std::clamp<Element::Index>(pos, 0, size), std::move(element)});
    apply({page, &layer, {}, std::move(added)});
    return raw;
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

    Change change{page, &layer, {}, {}};
    // Bottom to top, so that both lists come out ordered
    std::ptrdiff_t shift = 0;  // how much the replacements below have moved what follows
    auto& elements = layer.getElements();
    for (size_t i = 0; i < elements.size() && !wanted.empty(); ++i) {
        const auto it = wanted.find(elements[i].get());
        if (it == wanted.end()) {
            continue;
        }
        change.removed.push_back({elements[i].get(), static_cast<Element::Index>(i), nullptr});
        std::ptrdiff_t pos = static_cast<std::ptrdiff_t>(i) + shift;
        for (ElementPtr& e: replacements[it->second].by) {
            Element* raw = e.get();
            change.added.push_back({raw, static_cast<Element::Index>(pos++), std::move(e)});
        }
        shift += static_cast<std::ptrdiff_t>(replacements[it->second].by.size()) - 1;
        wanted.erase(it);
    }
    if (!wanted.empty()) {
        g_warning("Could not remove %zu elements from a layer, they are not on it", wanted.size());
    }
    apply(std::move(change));
}

void EditRecorder::reorder(const PageRef& page, Layer& layer, const std::vector<const Element*>& order) {
    auto& elements = layer.getElements();
    xoj_assert(order.size() == elements.size());
    std::unordered_map<const Element*, size_t> from;
    from.reserve(elements.size());
    for (size_t i = 0; i < elements.size(); ++i) {
        from.emplace(elements[i].get(), i);
    }

    // Only those which change their place are taken off and put back; the others stay where they are
    Change change{page, &layer, {}, {}, true};
    for (size_t i = 0; i < elements.size(); ++i) {
        if (elements[i].get() != order[i]) {
            const auto pos = static_cast<Element::Index>(i);
            change.removed.push_back({elements[i].get(), pos, nullptr});
            change.added.push_back({elements[from.at(order[i])].get(), pos, nullptr});
        }
    }
    if (!change.removed.empty()) {
        apply(std::move(change));
    }
}

void EditRecorder::changesWholePage(const PageRef& page) { this->log.wholePages.push_back(page); }

void EditRecorder::revert(Document& doc, Log& log) {
    std::lock_guard lock(doc);
    for (auto c = log.changes.rbegin(); c != log.changes.rend(); ++c) {
        play(*c, c->added, c->removed);
    }
}

void EditRecorder::reapply(Document& doc, Log& log) {
    std::lock_guard lock(doc);
    for (Change& c: log.changes) {
        play(c, c.removed, c.added);
    }
}

void EditRecorder::tell(const Log& log) {
    for (const Change& c: log.changes) {
        if (!c.moves) {
            for (const Slot& s: c.removed) {
                c.page->fireElementChanged(s.element);
            }
        }
        for (const Slot& s: c.added) {
            c.page->fireElementChanged(s.element);
        }
    }
    for (const PageRef& page: log.wholePages) {
        page->firePageChanged();
    }
}

void EditRecorder::rollback() {
    revert(*this->doc, this->log);
    tell(this->log);
    this->log = {};
}

UndoActionPtr EditRecorder::finish(std::string text) {
    if (this->log.changes.empty()) {
        this->log = {};
        return nullptr;
    }
    auto step = std::make_unique<Step>(*this->doc, std::move(this->log), std::move(text));
    this->log = {};
    return step;
}
