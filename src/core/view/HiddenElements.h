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
 * Made by whoever draws something of the page itself (the open text editor), on the UI thread, and handed to who draws
 * the page. Never changes after it was made: a render job keeps a reference while it runs.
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

private:
    const Set elements;
    const Set texts;
};

/// Null when nothing is hidden, so that drawing a page then costs nothing more
using HiddenElementsPtr = std::shared_ptr<const HiddenElements>;

}  // namespace xoj::view
