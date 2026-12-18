/*
 * Xournal++
 *
 * Which of the theme's resize cursors fits a resize direction
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cmath>

namespace xoj::cursor {

/// The four resize cursors every cursor theme has (ew-, nwse-, ns-, nesw-resize), 45 degrees apart from horizontal
enum class ResizeAxis { EW, NWSE, NS, NESW };

/**
 * @param degrees Direction of the resize in screen coordinates (y down): 0 = horizontal, 45 = towards the bottom
 *                right. Any value; a direction and its opposite give the same axis.
 * @return the closest of the four theme axes
 */
inline auto nearestResizeAxis(double degrees) -> ResizeAxis {
    double d = std::fmod(degrees, 180.0);
    if (d < 0) {
        d += 180.0;
    }
    return static_cast<ResizeAxis>(static_cast<int>(std::lround(d / 45.0)) % 4);
}

}  // namespace xoj::cursor
