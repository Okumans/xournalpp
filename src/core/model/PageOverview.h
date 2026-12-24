/*
 * Xournal++
 *
 * What there is on a page, to tell what a PageChange would do to it
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <vector>    // for vector

#include "model/PageTransform.h"  // for PageSize, PageChange
#include "util/Rectangle.h"       // for Rectangle

class Document;
class XojPage;

namespace xoj {

struct PageOverview {
    enum class Background { PATTERN, IMAGE, PDF };

    PageSize size{};
    Background background = Background::PATTERN;
    bool annotated = false;
    /// The part of the page that has annotations. Not those that are outside already.
    std::optional<xoj::util::Rectangle<double>> annotations{};

    static PageOverview of(const XojPage& page);
    /// Of all pages. The caller holds the lock of the document.
    static std::vector<PageOverview> of(const Document& doc);

    /// Whether annotations that are on the page now would be outside of it, at least partly
    bool losesAnnotations(const PageChange& change) const;
    /// Whether the page would not show all of its PDF page or image
    bool cutsBackground(const PageChange& change) const;
};

}  // namespace xoj
