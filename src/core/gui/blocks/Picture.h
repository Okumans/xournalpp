/*
 * Xournal++
 *
 * A picture which a block shows: its pixels, and how many of them a panel may hold
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>        // for size_t
#include <memory>         // for shared_ptr
#include <unordered_set>  // for unordered_set

#include <cairo.h>  // for cairo_surface_t

#include "model/PictureDecoding.h"  // for PictureDecoding

namespace xoj::blocks {

/// Unpacked beside the main thread, ARGB32. Nothing is drawn on it any more
struct Picture {
    std::shared_ptr<PictureDecoding> source;

    explicit operator bool() const { return static_cast<bool>(source); }
    int width() const;
    int height() const;
    /// nullptr as long as it is being unpacked, or if it cannot be read
    cairo_surface_t* pixels() const { return source ? source->pixels() : nullptr; }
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
