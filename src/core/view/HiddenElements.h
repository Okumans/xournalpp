/*
 * Xournal++
 *
 * What a view leaves out of a page, as somebody else draws it now
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>         // for shared_ptr
#include <unordered_set>  // for unordered_set
#include <utility>        // for move

class Element;

namespace xoj::view {

/**
 * Made by whoever draws something of the page itself (the open text editor, the selection), on the UI thread, and
 * handed to who draws the page. Never changes after it was made: a render job keeps a reference while it runs.
 *
 * The elements are compared, never read: they may have been deleted since.
 */
class HiddenElements {
public:
    using Set = std::unordered_set<const Element*>;

    /// @param elements left out altogether
    /// @param texts drawn without the text they carry: the label of a shape
    HiddenElements(Set elements, Set texts): elements(std::move(elements)), texts(std::move(texts)) {}

    bool hides(const Element* e) const { return elements.contains(e); }
    bool hidesTextOf(const Element* e) const { return texts.contains(e); }

    /// What one of them hides, or the other
    HiddenElements(const HiddenElements& a, const HiddenElements& b): elements(a.elements), texts(a.texts) {
        elements.insert(b.elements.begin(), b.elements.end());
        texts.insert(b.texts.begin(), b.texts.end());
    }

private:
    Set elements;
    Set texts;
};

/// Null when nothing is hidden, so that drawing a page then costs nothing more
using HiddenElementsPtr = std::shared_ptr<const HiddenElements>;

inline HiddenElementsPtr unite(HiddenElementsPtr a, HiddenElementsPtr b) {
    return !a ? b : !b ? a : std::make_shared<const HiddenElements>(*a, *b);
}

}  // namespace xoj::view
