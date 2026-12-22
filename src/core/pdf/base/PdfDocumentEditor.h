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

#include "filesystem.h"  // for path

namespace xoj::pdf {

using PdfBytes = std::shared_ptr<const std::string>;

struct PdfEditResult {
    PdfBytes bytes;             ///< The edited PDF, nullptr upon failure
    std::vector<size_t> pages;  ///< For each requested page, where it is in the edited PDF
    std::string errorMessage;   ///< Set upon failure

    explicit operator bool() const { return bytes != nullptr; }
};

struct PdfPageRotation {
    size_t page = 0;
    int degreesCW = 0;  ///< A multiple of 90
    /// Leaves the page as it is, and appends a rotated copy: for a page that something else shows as well
    bool copy = false;
};

/**
 * Every function takes an immutable PDF and returns a new one. Page numbers are 0-based. The pages of the given PDF
 * keep their numbers, except in pruneToPages(). Without QPDF support, all of them fail.
 */
class PdfDocumentEditor {
public:
    /// The equivalent of an angle (a multiple of 90) in {0, 90, 180, 270}
    static int normalizeDegrees(int degreesCW);

    /// Appends the given pages of a file. An empty base stands for a PDF without pages.
    static PdfEditResult appendPagesFromFile(const PdfBytes& base, const fs::path& source,
                                             const std::vector<size_t>& pages, const std::string& password = "");

    /// Applies the rotations one after the other
    static PdfEditResult rotatePages(const PdfBytes& base, const std::vector<PdfPageRotation>& rotations,
                                     const std::string& password = "");

    /// Whether pruneToPages() can remove pages
    static bool canPrune();
    /**
     * Removes all pages but the given ones, which keep their order.
     * The rest of the PDF stays: bookmarks (those of removed pages lead nowhere), metadata, encryption.
     * @param pages Ascending, without duplicates
     * @return base itself if there is nothing to remove, nullptr upon failure
     */
    static PdfBytes pruneToPages(const PdfBytes& base, const std::vector<size_t>& pages,
                                 const std::string& password = "", std::string* errorMessage = nullptr);
};

}  // namespace xoj::pdf
