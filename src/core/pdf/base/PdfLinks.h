/*
 * Xournal++
 *
 * The links of the elements, as they are written to a PDF
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <optional>  // for optional
#include <string>    // for string
#include <vector>    // for vector

#include <cairo.h>  // for cairo_t

#include "model/LinkTarget.h"  // for PageId, PageNumbers
#include "util/Rectangle.h"    // for Rectangle

class Layer;
class XojPage;
class XojPdfPage;

namespace xoj::pdf {

/// The pages of a PDF that is being written. A link to a page that is not among them leads nowhere, and is left out.
class ExportedPages final: public PageNumbers {
public:
    /// The next pages of the PDF show this page of the notebook. A page that is exported layer by layer has several (or
    /// none), a link to it leads to the first one.
    void add(const XojPage& page, size_t count = 1);

    std::optional<size_t> numberOf(PageId page) const override;
    std::optional<PageId> pageAt(size_t number) const override;
    std::optional<size_t> numberOfPdfPage(size_t pdfPage) const override;

private:
    struct Entry {
        PageId page;
        size_t pdfPage;  ///< npos if there is none
    };
    std::vector<Entry> entries;
};

/// A part of a page to click on
struct PdfLink {
    xoj::util::Rectangle<double> area;  ///< in the coordinates of the page of the notebook
    std::string uri;                    ///< see toUri. Empty for a link to a page.
    std::optional<size_t> page;         ///< the number of the page in the PDF (counted from 0)
};

std::vector<const Layer*> visibleLayersOf(const XojPage& page);

/// The links of the elements and of the words in them, from the lowest to the topmost one. The caller holds the
/// document lock.
/// @param background the page of the PDF they are drawn on, or nullptr
std::vector<PdfLink> collectLinks(const std::vector<const Layer*>& layers, const PageNumbers& pages,
                                  XojPdfPage* background);

/// Writes the links to the current page of a PDF surface. Any other surface ignores them. The context has the
/// transformation the page was drawn with.
void writeLinks(cairo_t* cr, const std::vector<PdfLink>& links);

/// An address as a URI: those have only ASCII characters, the others are percent-encoded
std::string toUri(const std::string& address);

/// The attribute of a cairo link or bookmark which leads to this address
std::string uriAttribute(const std::string& uri);

}  // namespace xoj::pdf
