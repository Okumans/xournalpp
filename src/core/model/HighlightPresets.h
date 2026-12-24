/*
 * Xournal++
 *
 * The preset highlight colors: the one list for marking PDF text and for the background of text elements
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>    // for array
#include <cstdint>  // for uint8_t

#include "util/Color.h"  // for Color

namespace xoj::highlight {

struct Preset {
    const char* label;  ///< N_()
    Color color;        ///< Opaque: each use brings its own opacity
};

const std::array<Preset, 6>& presets();

/// The opacity of a preset behind text: the text stays readable on it on white and on dark paper
constexpr uint8_t TEXT_ALPHA = 0x80;

/// The color a text highlight starts with: the first preset, with TEXT_ALPHA
Color defaultTextColor();

}  // namespace xoj::highlight
