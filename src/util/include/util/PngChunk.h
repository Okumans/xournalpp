/*
 * Xournal++
 *
 * Read, insert and remove named chunks in PNG files
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace xoj::png {

/// Whether `name` is a valid 4-letter PNG chunk type (ASCII A-Z or a-z)
bool isValidChunkName(std::string_view name);

/**
 * Finds the payload of the named chunk before IEND, verifying the PNG framing and the chunk's CRC32.
 * Returns a view into `png`, or std::nullopt if the PNG is malformed, the chunk is absent, there is more than one
 * chunk of that name, or its CRC32 does not match.
 */
std::optional<std::string_view> findChunk(std::string_view png, std::string_view name);

/**
 * Returns a copy of `png` with a chunk named `name` carrying `data` placed directly after IHDR.
 * Any existing chunks of the same name before IEND are replaced.
 * Returns std::nullopt if `name` is invalid, `data` is larger than PNG allows, or `png` is not a well-formed PNG.
 */
std::optional<std::string> insertChunk(std::string_view png, std::string_view name, std::string_view data);

/**
 * Removes all chunks named `name` before IEND from `png`.
 * Returns std::nullopt if `name` is invalid, `png` is not a well-formed PNG, or no chunk of that name is present.
 */
std::optional<std::string> removeChunk(std::string_view png, std::string_view name);

}  // namespace xoj::png
