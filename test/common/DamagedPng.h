/*
 * Xournal++
 *
 * A PNG file whose structure is whole and whose pixels cannot be read: for the tests
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>

#include "filesystem.h"

namespace xoj::test {

/// Overwrites the middle of the pixel data of a PNG file
inline void damagePixelsOf(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::string bytes(std::istreambuf_iterator<char>(in), {});
    in.close();
    const size_t data = bytes.find("IDAT") + 4;
    std::fill_n(bytes.begin() + static_cast<std::ptrdiff_t>(data + 2), 16, '\xff');
    std::ofstream(file, std::ios::binary) << bytes;
}

}  // namespace xoj::test
