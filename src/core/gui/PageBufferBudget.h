/*
 * Xournal++
 *
 * Which rendered pages fit into the memory allowed for them
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for stable_sort
#include <cstddef>    // for size_t
#include <numeric>    // for iota
#include <vector>     // for vector

namespace xoj::gui {

/// What the rendered buffers of the pages may take, those of the visible pages included
constexpr std::size_t PAGE_BUFFER_BUDGET = std::size_t{512} * 1024 * 1024;

struct PageBufferCost {
    std::size_t bufferBytes = 0;   ///< of the rendered page, estimated if it is not rendered yet
    std::size_t textureBytes = 0;  ///< of the copy the canvas made to paint it, 0 if there is none
    std::size_t distance = 0;      ///< from the current page: the smaller, the more the page is worth keeping
    bool exempt = false;           ///< visible: kept whatever it costs, but the others get what it leaves
};

enum class PageBufferFate {
    KEEP,
    KEEP_WITHOUT_TEXTURES,  ///< the textures can be made again from the buffer
    DROP                    ///< do not keep or load the buffer
};

/**
 * Spend the budget on the nearest pages first. Once a page does not fit, no farther one is kept either, so that a
 * farther page never takes the place of a nearer one.
 *
 * @return the fate of each page, in the order of `pages`
 */
inline std::vector<PageBufferFate> planPageBuffers(const std::vector<PageBufferCost>& pages, std::size_t budget) {
    std::vector<PageBufferFate> fates(pages.size(), PageBufferFate::KEEP);
    std::size_t used = 0;
    for (const auto& p: pages) {
        if (p.exempt) {
            used += p.bufferBytes + p.textureBytes;
        }
    }

    std::vector<std::size_t> nearestFirst(pages.size());
    std::iota(nearestFirst.begin(), nearestFirst.end(), std::size_t{0});
    std::stable_sort(nearestFirst.begin(), nearestFirst.end(),
                     [&](std::size_t a, std::size_t b) { return pages[a].distance < pages[b].distance; });

    bool spent = false;
    for (const std::size_t i: nearestFirst) {
        const auto& p = pages[i];
        if (p.exempt) {
            continue;
        }
        spent = spent || used + p.bufferBytes > budget;
        if (spent) {
            fates[i] = PageBufferFate::DROP;
            continue;
        }
        used += p.bufferBytes;
        if (used + p.textureBytes > budget) {
            fates[i] = PageBufferFate::KEEP_WITHOUT_TEXTURES;
        } else {
            used += p.textureBytes;
        }
    }
    return fates;
}

}  // namespace xoj::gui
