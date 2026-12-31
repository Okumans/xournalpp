/*
 * Xournal++
 *
 * A picture which a block shows: its pixels, and how many of them a panel may hold
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <unordered_set>  // for unordered_set

#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr

namespace xoj::blocks {

/// Unpacked, ARGB32. Nothing is drawn on it any more
struct Picture {
    xoj::util::raii::CairoSurfaceSPtr pixels;

    int width() const;
    int height() const;
};

/// What the pictures of one content may take together
class PictureBudget {
public:
    static constexpr size_t MOST_PIXELS = 50'000'000;
    /// @return whether there is room for it. The same picture takes room once
    bool take(const Picture& picture);

private:
    size_t left = MOST_PIXELS;
    std::unordered_set<const void*> taken;
};

}  // namespace xoj::blocks
