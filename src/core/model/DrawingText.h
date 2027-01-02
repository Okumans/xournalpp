/*
 * Xournal++
 *
 * A Drawing as JSON text (and zlib-packed for the xoDW PNG chunk), and back
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "model/Drawing.h"

namespace xoj::drawing {

/// The PNG chunk name carrying a zlib-packed JSON drawing
inline constexpr std::string_view CHUNK_NAME = "xoDW";

/// Limits of a stored drawing (custom-elements-design.md section 1.7)
struct Limits {
    Drawing::Limits drawing = Drawing::ELEMENT_LIMITS;
    size_t maxTextBytes = Drawing::MAX_TEXT_BYTES;
    size_t maxJsonBytes = size_t{2} << 20;  ///< 2 MiB unpacked
    size_t maxJsonValues = 40'000;
    double minTextStretch = 0.7;
    double maxTextStretch = 1.4;
    double maxShortTextDeltaEm = 0.5;
};

inline constexpr Limits DEFAULT_LIMITS{};

/// Result of writing a drawing to JSON or zlib-packed bytes
struct Written {
    std::string bytes;    ///< JSON text (toJson) or zlib-packed JSON (pack); empty on failure
    std::string problem;  ///< non-empty on failure
    explicit operator bool() const { return problem.empty(); }
};

/// Result of reading a drawing from JSON or zlib-packed bytes
struct ReadResult {
    /// The drawing, or nullptr if unreadable, unknown, over a limit, missing a glyph, or stretched too far
    std::shared_ptr<const Drawing> drawing;
    /// Top-level "words" string if present and valid (preserved even when an item is unknown or a font fails)
    std::string words;
    /// Whether "words" was readable from the JSON (even if `drawing` is nullptr because of an unknown item or font)
    bool hasWords = false;
    /// Why `drawing` is nullptr (empty when `drawing` succeeded)
    std::string problem;
    /// JSON bytes unpacked (for document-wide budget tracking)
    size_t unpackedBytes = 0;
    /// JSON values parsed (for document-wide budget tracking)
    size_t jsonValues = 0;
};

/// Converts a drawing to JSON text, checking all reader limits.
Written toJson(const Drawing& drawing, std::string_view words = {}, const Limits& limits = DEFAULT_LIMITS);

/// Reads a drawing from JSON text, checking all limits, unknown fields/types, missing glyphs, and text stretch.
ReadResult fromJson(std::string_view json, const Limits& limits = DEFAULT_LIMITS);

/// Converts a drawing to zlib-packed JSON bytes (ready for the xoDW PNG chunk), checking all reader limits.
Written pack(const Drawing& drawing, std::string_view words = {}, const Limits& limits = DEFAULT_LIMITS);

/// Unpacks zlib-packed JSON bytes (from the xoDW PNG chunk) and reads the drawing.
ReadResult unpack(std::string_view packed, const Limits& limits = DEFAULT_LIMITS);

/// Packs `drawing` and inserts it into `png` as the xoDW chunk directly after IHDR.
/// Returns std::nullopt and sets `problem` if packing or PNG chunk insertion fails.
std::optional<std::string> writeIntoPng(std::string_view png, const Drawing& drawing, std::string_view words,
                                        std::string& problem, const Limits& limits = DEFAULT_LIMITS);

/// Extracts the xoDW chunk from `png`, unpacks it, and reads the drawing.
ReadResult readFromPng(std::string_view png, const Limits& limits = DEFAULT_LIMITS);

}  // namespace xoj::drawing
