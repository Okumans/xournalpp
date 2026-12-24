#include "PrintPages.h"

#include <algorithm>  // for all_of, max, min, remove_if, reverse
#include <iterator>   // for next

#include <glib.h>  // for g_free

#include "util/Assert.h"      // for xoj_assert
#include "util/safe_casts.h"  // for strict_cast

namespace xoj::printing {

PrintRange readPrintRange(GtkPrintSettings* settings) {
    PrintRange range;
    range.pages = gtk_print_settings_get_print_pages(settings);
    int count = 0;
    GtkPageRange* ranges = gtk_print_settings_get_page_ranges(settings, &count);
    range.ranges.assign(ranges, std::next(ranges, count));
    g_free(ranges);
    return range;
}

void writeSelection(GtkPrintSettings* settings, const std::vector<bool>& selection) {
    std::vector<GtkPageRange> ranges;
    for (size_t p = 0; p < selection.size(); ++p) {
        if (!selection[p]) {
            continue;
        }
        const int page = strict_cast<int>(p);
        if (!ranges.empty() && ranges.back().end == page - 1) {
            ranges.back().end = page;
        } else {
            ranges.push_back({page, page});
        }
    }
    xoj_assert(!ranges.empty());
    gtk_print_settings_set_print_pages(settings, GTK_PRINT_PAGES_RANGES);
    gtk_print_settings_set_page_ranges(settings, ranges.data(), strict_cast<int>(ranges.size()));
}

bool isInPageSet(GtkPageSet pageSet, size_t page) {
    switch (pageSet) {
        case GTK_PAGE_SET_ODD:
            return page % 2 == 0;
        case GTK_PAGE_SET_EVEN:
            return page % 2 == 1;
        case GTK_PAGE_SET_ALL:
        default:
            return true;
    }
}

std::vector<size_t> collectRange(const PrintRange& range, size_t pageCount, size_t currentPage) {
    std::vector<size_t> pages;
    switch (range.pages) {
        case GTK_PRINT_PAGES_CURRENT:
            if (currentPage < pageCount) {
                pages.push_back(currentPage);
            }
            break;
        case GTK_PRINT_PAGES_RANGES:
            for (const auto& [first, last]: range.ranges) {
                const int lastPage = strict_cast<int>(pageCount) - 1;
                const int end = last == -1 ? lastPage : std::min(last, lastPage);  // -1: up to the last page
                for (int p = std::max(first, 0); p <= end; p++) {
                    pages.push_back(static_cast<size_t>(p));
                }
            }
            break;
        case GTK_PRINT_PAGES_ALL:
        case GTK_PRINT_PAGES_SELECTION:
        default:
            for (size_t p = 0; p < pageCount; p++) {
                pages.push_back(p);
            }
            break;
    }
    return pages;
}

std::vector<size_t> collectPages(const PrintRange& range, const PageHandling& handling, size_t pageCount,
                                 size_t currentPage) {
    std::vector<size_t> pages = collectRange(range, pageCount, currentPage);
    pages.erase(std::remove_if(pages.begin(), pages.end(), [&](size_t p) { return !isInPageSet(handling.pageSet, p); }),
                pages.end());

    if (handling.reverse) {
        std::reverse(pages.begin(), pages.end());
    }

    const auto copies = static_cast<size_t>(std::max(handling.copies, 1));
    if (copies == 1) {
        return pages;
    }
    std::vector<size_t> all;
    all.reserve(pages.size() * copies);
    if (handling.collate) {
        for (size_t c = 0; c < copies; c++) {
            all.insert(all.end(), pages.begin(), pages.end());
        }
    } else {
        for (size_t p: pages) {
            all.insert(all.end(), copies, p);
        }
    }
    return all;
}

GtkPageOrientation orientationOf(const std::vector<size_t>& pages, const std::vector<bool>& pageIsLandscape) {
    const bool landscape =
            !pages.empty() && std::all_of(pages.begin(), pages.end(), [&](size_t p) { return pageIsLandscape.at(p); });
    return landscape ? GTK_PAGE_ORIENTATION_LANDSCAPE : GTK_PAGE_ORIENTATION_PORTRAIT;
}

}  // namespace xoj::printing
