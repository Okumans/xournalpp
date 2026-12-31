/*
 * Xournal++
 *
 * Which number read from a file, the clipboard or a setting can be the length of something
 *
 * @license GNU GPLv2 or later
 */

#pragma once

namespace xoj::util {

/**
 * A size of a page or a font, or the width of a line of text: more than zero, and small enough for Pango, which counts
 * in 1/1024 of a point, as int. False for "nan" and "inf".
 */
constexpr bool isUsableLength(double length) { return length > 0 && length <= 1e6; }

}  // namespace xoj::util
