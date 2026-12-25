/*
 * Xournal++
 *
 * Which pages a print job prints, and in which order
 *
 * @license GNU GPLv2 or later
 */

#include <vector>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include "control/PrintPages.h"
#include "util/raii/GObjectSPtr.h"

using namespace xoj::printing;
using Pages = std::vector<size_t>;

namespace {
constexpr size_t PAGE_COUNT = 6;
constexpr size_t CURRENT = 3;

/// Pages 2, 4, 5 and 6
const PrintRange RANGES{GTK_PRINT_PAGES_RANGES, {{1, 1}, {3, 5}}};

Pages collect(const PrintRange& range, const PageHandling& handling = {}) {
    return collectPages(range, handling, PAGE_COUNT, CURRENT);
}
}  // namespace

TEST(PrintPages, testChoice) {
    EXPECT_EQ(collect({}), (Pages{0, 1, 2, 3, 4, 5}));
    EXPECT_EQ(collect({GTK_PRINT_PAGES_CURRENT}), (Pages{3}));
    EXPECT_EQ(collect(RANGES), (Pages{1, 3, 4, 5}));
    EXPECT_EQ(collectPages({GTK_PRINT_PAGES_CURRENT}, {}, 3, 3), Pages{}) << "There is no current page";
    // Ranges that are kept from another choice do not matter
    EXPECT_EQ(collect({GTK_PRINT_PAGES_CURRENT, {{0, 1}}}), (Pages{3}));
}

TEST(PrintPages, testRangesAsTyped) {
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES, {{4, 5}, {0, 0}, {4, 4}}}), (Pages{4, 5, 0, 4}));
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES, {{4, 99}, {-3, 0}}}), (Pages{4, 5, 0}));
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES, {{6, 9}}}), Pages{});
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES}), Pages{});
}

/// GTK's range entry reads "3-" as everything from page 3 on, and says so with an end of -1
TEST(PrintPages, testRangeWithoutAnEnd) {
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES, {{0, 0}, {2, -1}}}), (Pages{0, 2, 3, 4, 5}));

    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_settings_new(), xoj::util::adopt);
    gtk_print_settings_set_print_pages(settings.get(), GTK_PRINT_PAGES_RANGES);
    GtkPageRange open{4, -1};
    gtk_print_settings_set_page_ranges(settings.get(), &open, 1);
    EXPECT_EQ(collect(readPrintRange(settings.get())), (Pages{4, 5}));
}

TEST(PrintPages, testPageSetReverseAndCopiesOfASelection) {
    struct Case {
        PageHandling handling;
        Pages expected;
    };
    const Case cases[] = {
            {{GTK_PAGE_SET_ALL, true, 1, false}, {5, 4, 3, 1}},
            {{GTK_PAGE_SET_ALL, false, 2, true}, {1, 3, 4, 5, 1, 3, 4, 5}},
            {{GTK_PAGE_SET_ALL, false, 2, false}, {1, 1, 3, 3, 4, 4, 5, 5}},
            {{GTK_PAGE_SET_ALL, true, 2, true}, {5, 4, 3, 1, 5, 4, 3, 1}},
            {{GTK_PAGE_SET_ALL, true, 2, false}, {5, 5, 4, 4, 3, 3, 1, 1}},
            {{GTK_PAGE_SET_ODD, false, 1, false}, {4}},
            {{GTK_PAGE_SET_ODD, true, 3, true}, {4, 4, 4}},
            {{GTK_PAGE_SET_EVEN, false, 1, false}, {1, 3, 5}},
            {{GTK_PAGE_SET_EVEN, true, 1, false}, {5, 3, 1}},
            {{GTK_PAGE_SET_EVEN, false, 2, true}, {1, 3, 5, 1, 3, 5}},
            {{GTK_PAGE_SET_EVEN, true, 2, true}, {5, 3, 1, 5, 3, 1}},
            {{GTK_PAGE_SET_EVEN, true, 2, false}, {5, 5, 3, 3, 1, 1}},
            {{GTK_PAGE_SET_ALL, false, 0, false}, {1, 3, 4, 5}},
    };
    for (const auto& c: cases) {
        EXPECT_EQ(collect(RANGES, c.handling), c.expected)
                << "page set " << c.handling.pageSet << ", reverse " << c.handling.reverse << ", copies "
                << c.handling.copies << ", collate " << c.handling.collate;
    }
    EXPECT_EQ(collect({GTK_PRINT_PAGES_RANGES, {{1, 1}}}, {GTK_PAGE_SET_ODD}), Pages{});
}

TEST(PrintPages, testSelectionGoesThroughThePrintSettings) {
    xoj::util::GObjectSPtr<GtkPrintSettings> settings(gtk_print_settings_new(), xoj::util::adopt);
    EXPECT_EQ(collect(readPrintRange(settings.get())), (Pages{0, 1, 2, 3, 4, 5}));

    for (const std::vector<bool>& selection: {std::vector<bool>{false, true, false, true, true, true},
                                              std::vector<bool>{true, false, false, false, false, false},
                                              std::vector<bool>{true, true, true, true, true, true}}) {
        writeSelection(settings.get(), selection);
        const PrintRange range = readPrintRange(settings.get());
        EXPECT_EQ(range.pages, GTK_PRINT_PAGES_RANGES);
        Pages expected;
        for (size_t p = 0; p < selection.size(); ++p) {
            if (selection[p]) {
                expected.push_back(p);
            }
        }
        EXPECT_EQ(collect(range), expected);
    }
}

TEST(PrintPages, testOrientationIsLandscapeOnlyIfAllPagesAre) {
    const std::vector<bool> landscape{true, false, true, true, false};
    EXPECT_EQ(orientationOf({0, 2, 3}, landscape), GTK_PAGE_ORIENTATION_LANDSCAPE);
    EXPECT_EQ(orientationOf({3}, landscape), GTK_PAGE_ORIENTATION_LANDSCAPE);
    EXPECT_EQ(orientationOf({1, 4}, landscape), GTK_PAGE_ORIENTATION_PORTRAIT);
    EXPECT_EQ(orientationOf({0, 1, 2, 3}, landscape), GTK_PAGE_ORIENTATION_PORTRAIT) << "Mixed";
    EXPECT_EQ(orientationOf({}, landscape), GTK_PAGE_ORIENTATION_PORTRAIT);
}
