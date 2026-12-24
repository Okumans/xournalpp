/*
 * Xournal++
 *
 * Where a link leads
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <cstdint>      // for uint64_t
#include <memory>       // for shared_ptr
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

class LinkDestination;

/// Names a page for as long as the program runs, wherever it is moved to, and also while it is deleted and may come
/// back by undo. Every page has its own, a copy of a page too. Another notebook has no page with the same id.
using PageId = uint64_t;
PageId newPageId();

/// Translates between pages and their numbers (counted from 0) in a notebook, or in the part of it that is exported
class PageNumbers {
public:
    virtual ~PageNumbers() = default;
    virtual std::optional<size_t> numberOf(PageId page) const = 0;
    virtual std::optional<PageId> pageAt(size_t number) const = 0;
    /// The page that shows a page of the PDF in the background
    virtual std::optional<size_t> numberOfPdfPage(size_t pdfPage) const = 0;
};

/// What can be done to follow a link. The user interface implements it: the model does not know it.
class LinkNavigator {
public:
    virtual ~LinkNavigator() = default;
    virtual void openUrl(const std::string& url) = 0;
    virtual void showPage(PageId page) = 0;
    virtual void showPdfDestination(const LinkDestination& destination) = 0;
};

/// A place a link is written to: the file of the notebook, an exported PDF, ...
class LinkWriter {
public:
    virtual ~LinkWriter() = default;
    virtual void writeUrl(const std::string& url) = 0;
    /// @param number the number of the page (counted from 0)
    virtual void writePage(size_t number) = 0;
};

/**
 * Where a link leads. It never changes, so that elements, their copies, undo actions and the threads that render and
 * save can share it. A new kind of target is a new subclass, which says how it is followed, described and written.
 */
class LinkTarget {
public:
    virtual ~LinkTarget() = default;

    virtual void follow(LinkNavigator& navigator) const = 0;

    /// Where the link leads, in words for the user ("Go to page 5"). Plain text, not markup. Empty if there is nothing
    /// to say. The caller holds the document lock.
    virtual std::string describe(const PageNumbers& pages) const = 0;

    /// Tells the writer about the target, or nothing if it does not lead anywhere (its page is not among `pages`).
    /// The caller holds the document lock.
    virtual void write(LinkWriter& writer, const PageNumbers& pages) const = 0;

    /// Whether the target leads somewhere, for a paste into another notebook. The caller holds the document lock.
    virtual bool isWithin(const PageNumbers& pages) const = 0;

    /// The target for the clipboard, see linkFromClipboardText
    virtual std::string toClipboardText() const = 0;

    virtual bool equals(const LinkTarget& other) const = 0;
};

using LinkTargetPtr = std::shared_ptr<const LinkTarget>;

bool sameTarget(const LinkTargetPtr& a, const LinkTargetPtr& b);

/// The target all of them are (nullptr: there is none), or nothing if they differ
std::optional<LinkTargetPtr> commonTarget(const std::vector<LinkTargetPtr>& targets);

/// A web address (or any other address)
class UrlTarget final: public LinkTarget {
public:
    explicit UrlTarget(std::string url);

    void follow(LinkNavigator& navigator) const override;
    std::string describe(const PageNumbers& pages) const override;
    void write(LinkWriter& writer, const PageNumbers& pages) const override;
    bool isWithin(const PageNumbers& pages) const override;
    std::string toClipboardText() const override;
    bool equals(const LinkTarget& other) const override;

private:
    std::string url;
};

/// A page of the same notebook
class PageTarget final: public LinkTarget {
public:
    explicit PageTarget(PageId page);

    void follow(LinkNavigator& navigator) const override;
    std::string describe(const PageNumbers& pages) const override;
    void write(LinkWriter& writer, const PageNumbers& pages) const override;
    bool isWithin(const PageNumbers& pages) const override;
    std::string toClipboardText() const override;
    bool equals(const LinkTarget& other) const override;

private:
    PageId page;
};

/// A place in the PDF in the background, as a link of that PDF gives it. Elements do not have such a target.
class PdfPageTarget final: public LinkTarget {
public:
    explicit PdfPageTarget(std::shared_ptr<const LinkDestination> destination);

    void follow(LinkNavigator& navigator) const override;
    std::string describe(const PageNumbers& pages) const override;
    void write(LinkWriter& writer, const PageNumbers& pages) const override;
    bool isWithin(const PageNumbers& pages) const override;
    std::string toClipboardText() const override;
    bool equals(const LinkTarget& other) const override;

private:
    std::shared_ptr<const LinkDestination> destination;
};

/// The target of a link of a PDF page
LinkTargetPtr linkFromPdf(std::shared_ptr<const LinkDestination> destination);

/**
 * A target as the text of the file: the address, or "#page=5" for the fifth page. Empty if there is no target, or if
 * it leads nowhere. The caller holds the document lock.
 */
std::string toLinkAddress(const LinkTargetPtr& target, const PageNumbers& pages);
std::string toLinkAddress(const LinkTarget& target, const PageNumbers& pages);

/// The opposite of toLinkAddress. A page that `pages` does not have gives a target that leads nowhere.
LinkTargetPtr linkFromAddress(std::string_view address, const PageNumbers& pages);

/// The opposite of LinkTarget::toClipboardText; nullptr for a text it does not know
LinkTargetPtr linkFromClipboardText(std::string_view text);

/// For a text that is one web address and nothing else (blanks around it do not count), as copied from a browser.
/// nullptr for any other text.
LinkTargetPtr linkFromWebAddress(std::string_view text);

/// Completes what the user typed: "example.org" becomes "https://example.org", "me@example.org" gets "mailto:"
std::string completeAddress(std::string_view typed);
