/*
 * Xournal++
 *
 * A page range for PDF export etc. (e.g. 1-2,5,7)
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

struct ElementRangeEntry {
    ElementRangeEntry() = default;                                             // pre c++20 requirement
    ElementRangeEntry(size_t first, size_t last): first(first), last(last) {}  // pre c++20 requirement
    size_t first{};
    size_t last{};
};

using ElementRangeVector = std::vector<ElementRangeEntry>;

namespace ElementRange {
ElementRangeVector parse(const std::string& str, size_t maxCount);
/**
 * The selection bitset of the pages a range text names, out of `count`. A blank text selects nothing; nullopt if the
 * text cannot be read.
 */
std::optional<std::vector<bool>> parseSelection(const std::string& str, size_t count);
/// Format a 0-based selection bitset into canonical compressed 1-based range notation (e.g. "1-3, 5, 8-10").
std::string format(const std::vector<bool>& selected);
};  // namespace ElementRange

/**
 * Aliases for page and layer ranges
 */
using PageRangeEntry = ElementRangeEntry;
using PageRangeVector = ElementRangeVector;
using LayerRangeEntry = ElementRangeEntry;
using LayerRangeVector = ElementRangeVector;
