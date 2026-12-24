/*
 * Xournal++
 *
 * Which link is at a point of a page, whatever makes it a link: a linked element, or the PDF in the background.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>    // for unique_ptr, shared_ptr
#include <optional>  // for optional
#include <vector>    // for vector

#include "model/LinkTarget.h"  // for LinkTargetPtr
#include "model/PageRef.h"     // for PageRef
#include "view/LinkLook.h"     // for LinkLook

class Document;

namespace xoj::interaction {

struct FoundLink {
    LinkTargetPtr target;
    std::shared_ptr<const xoj::view::LinkLook> look;
    /// The link is something Smart Select can take hold of: a plain click selects it, and does not follow the link
    bool isObject = false;
};

/// Something on a page that can be a link. A source only keeps what is still true until it is told of a change.
class LinkSource {
public:
    virtual ~LinkSource() = default;
    /// The link at (x, y), in page coordinates. The caller holds the document lock.
    virtual std::optional<FoundLink> at(const Document& doc, XojPage& page, double x, double y, double zoom) = 0;
    /// Elements were added, removed or changed
    virtual void elementsChanged() = 0;
    /// Anything on the page may have changed, its background too
    virtual void pageChanged() = 0;
};

/// The sources of a page, asked in turn. A new kind of link is a new source. For the UI thread.
class PageLinks {
public:
    PageLinks();
    ~PageLinks();

    /// Takes the document lock
    std::optional<FoundLink> at(Document& doc, const PageRef& page, double x, double y, double zoom);
    void elementsChanged();
    void pageChanged();

private:
    std::vector<std::unique_ptr<LinkSource>> sources;
};

/// The caller holds the document lock
bool hasLinkedElements(const XojPage& page);

/// The look of a linked element, for xoj::view::LinkMarks
std::unique_ptr<xoj::view::LinkLook> linkLookOf(const Element& e);

}  // namespace xoj::interaction
