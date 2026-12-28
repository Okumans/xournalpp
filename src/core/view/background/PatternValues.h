/*
 * Xournal++
 *
 * The lengths a pattern takes from its config. A file or pagetemplates.ini can say anything there: what is drawn, and
 * what the pen snaps to, is what these functions make of it. The config itself stays as it is, and is saved as it was.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>  // for max, min
#include <cmath>      // for abs
#include <string>     // for string

#include "model/BackgroundConfig.h"  // for BackgroundConfig

namespace xoj::view {

/**
 * The smallest spacing of lines and dots which is drawn, 0.7 mm. It is four times the usual line width, so lines are
 * still apart, and an A4 page holds at most 125 000 dots, which are drawn in a fraction of a second. Much below it a
 * page takes minutes and gigabytes.
 */
constexpr double MIN_PATTERN_SPACING = 2.0;
/// The widest line or dot, 8.5 mm: far more than any spacing needs, and cheap enough to draw
constexpr double MAX_PATTERN_LINE_WIDTH = 24.0;
/// Far outside of every page, and still a number to count lines with
constexpr double MAX_PATTERN_MARGIN = 1e6;

/// Zero and less is no spacing: `spacing` keeps its default. A smaller spacing than the smallest is drawn as that
inline void loadSpacing(const BackgroundConfig& config, double& spacing) {
    if (double value; config.loadValue(background_config_strings::CFG_RASTER, value) && value > 0.0) {
        spacing = std::max(value, MIN_PATTERN_SPACING);
    }
}

/// Less than zero is no width: `width` keeps its default
inline void loadLineWidth(const BackgroundConfig& config, const std::string& key, double& width) {
    if (double value; config.loadValue(key, value) && value >= 0.0) {
        width = std::min(value, MAX_PATTERN_LINE_WIDTH);
    }
}

/// Of either sign. A margin far outside of every page is none: `margin` keeps its default
inline void loadMargin(const BackgroundConfig& config, double& margin) {
    if (double value;
        config.loadValue(background_config_strings::CFG_MARGIN, value) && std::abs(value) <= MAX_PATTERN_MARGIN) {
        margin = value;
    }
}

/**
 * Dots as wide as their spacing touch: wider ones only cover each other, and a page of them takes many times as long.
 * Asked at the drawing, after the thicker lines of a preview.
 */
inline double dotWidth(double lineWidth, double spacing) { return std::min(lineWidth, spacing); }

}  // namespace xoj::view
