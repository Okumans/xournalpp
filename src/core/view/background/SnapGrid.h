/*
 * Xournal++
 *
 * The points of a paper to which the pen snaps
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional
#include <utility>   // for pair

namespace xoj::view {

/// A grid from an origin
struct SnapGrid {
    double xOffset = 0.0;
    double yOffset = 0.0;
    /// The distances of its points. Without: the grid size of the settings
    std::optional<std::pair<double, double>> step{};
};

}  // namespace xoj::view
