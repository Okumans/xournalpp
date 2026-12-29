/*
 * Xournal++
 *
 * Where a paper has its lines, so that the pen snaps to what one sees
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <vector>    // for vector

namespace xoj::view {

/// The places of the lines which run across one direction of a page
struct SnapLines {
    /// Ascending. Without any, the grid of the settings holds in this direction
    std::vector<double> at{};
    /// The distance of the lines, of which the snapping tolerance is a share. Without it they are single lines (a
    /// margin) on top of the grid of the settings, which holds beside them
    std::optional<double> spacing{};

    /// Lines at origin + i * step for i from `first` to `last`; none if `last` is smaller
    static SnapLines every(double step, double origin, int first, int last) {
        SnapLines res{{}, step};
        for (int i = first; i <= last; ++i) {
            res.at.push_back(origin + i * step);
        }
        return res;
    }
};

struct SnapGrid {
    SnapLines x{};  ///< lines down the page
    SnapLines y{};  ///< lines across it
    /// A lattice of triangles: of the places where the lines meet, only those whose two line numbers add up to an odd
    /// number are corners
    bool staggered = false;
};

}  // namespace xoj::view
