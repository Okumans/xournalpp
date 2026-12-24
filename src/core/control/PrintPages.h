/*
 * Xournal++
 *
 * Works out which pages a print job prints, and in which order
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <vector>   // for vector

#include <gtk/gtk.h>  // for GtkPageOrientation, GtkPageRange, GtkPageSet, GtkPrintPages, GtkPrintSettings

namespace xoj::printing {

/// The pages chosen in a print dialog, before the page set, the order and the copies come in
struct PrintRange {
    GtkPrintPages pages = GTK_PRINT_PAGES_ALL;
    std::vector<GtkPageRange> ranges{};  ///< 0-based. Only for GTK_PRINT_PAGES_RANGES.
};

/// What the application has to do by itself, because the printer does not
struct PageHandling {
    GtkPageSet pageSet = GTK_PAGE_SET_ALL;
    bool reverse = false;
    int copies = 1;
    bool collate = false;
};

PrintRange readPrintRange(GtkPrintSettings* settings);
/// Makes the settings print the selected pages. Needs at least one: GTK cannot express an empty selection.
void writeSelection(GtkPrintSettings* settings, const std::vector<bool>& selection);

/// Odd and even refer to the page numbers, which start at 1: the page with index 0 is odd
bool isInPageSet(GtkPageSet pageSet, size_t page);

/// The 0-based pages in the order chosen. A page may occur more than once.
std::vector<size_t> collectRange(const PrintRange& range, size_t pageCount, size_t currentPage);

/// The 0-based pages in printing order, copies included
std::vector<size_t> collectPages(const PrintRange& range, const PageHandling& handling, size_t pageCount,
                                 size_t currentPage);

/**
 * The orientation of the paper that suits the pages chosen: landscape if all of them are wider than high, portrait
 * otherwise, also for a mixture.
 * @param pageIsLandscape For every page of the document
 */
GtkPageOrientation orientationOf(const std::vector<size_t>& pages, const std::vector<bool>& pageIsLandscape);

}  // namespace xoj::printing
