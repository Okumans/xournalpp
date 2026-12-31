/*
 * Xournal++
 *
 * Page operations on a PDF held in memory
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <memory>   // for shared_ptr
#include <string>   // for string
#include <vector>   // for vector

#include "model/PageTransform.h"  // for PageTransform

#include "filesystem.h"  // for path

namespace xoj::pdf {

using PdfBytes = std::shared_ptr<const std::string>;

struct PdfEditResult {
    PdfBytes bytes;             ///< The edited PDF, nullptr upon failure
    std::vector<size_t> pages;  ///< For each requested page, where it is in the edited PDF
    std::string errorMessage;   ///< Set upon failure

    explicit operator bool() const { return bytes != nullptr; }
};

struct PdfPageTransform {
    size_t page = 0;
    /// In the coordinates of the page as it is displayed
    PageTransform transform{};
    /// Leaves the page as it is, and appends a transformed copy: for a page that something else shows as well
    bool copy = false;
};

/**
 * Every function takes an immutable PDF and returns a new one. Page numbers are 0-based. The pages of the given PDF
 * keep their numbers, except in pruneToPages(). Without QPDF support, all of them fail.
 */
class PdfDocumentEditor {
public:
    /// Whether the functions below work at all
    static bool isSupported();

    /// Appends the given pages of a file. An empty base stands for a PDF without pages. Nothing of the other pages of
    /// the file comes with them, see leaveOutPages().
    static PdfEditResult appendPagesFromFile(const PdfBytes& base, const fs::path& source,
                                             const std::vector<size_t>& pages, const std::string& password = "");

    /**
     * Turns and resizes pages, one after the other. Text, links, bookmarks, annotations and form fields stay with the
     * content. The new page shows nothing that was hidden before, but what it cuts off stays in the PDF: a later
     * transformation can bring it back. Copies share the content of the page.
     */
    static PdfEditResult transformPages(const PdfBytes& base, const std::vector<PdfPageTransform>& transforms,
                                        const std::string& password = "");

    /// Whether pruneToPages() can remove pages
    static bool canPrune();
    /**
     * Removes all pages but the given ones, which keep their order, with everything only they had (see
     * leaveOutPages()).
     * The rest of the PDF stays: bookmarks (those of removed pages lead nowhere), metadata, encryption.
     * @param pages Ascending, without duplicates
     * @return base itself if there is nothing to remove, nullptr upon failure
     */
    static PdfBytes pruneToPages(const PdfBytes& base, const std::vector<size_t>& pages,
                                 const std::string& password = "", std::string* errorMessage = nullptr);
};

}  // namespace xoj::pdf
