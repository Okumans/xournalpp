/*
 * Xournal++
 *
 * On-disk file fingerprint (full-resolution mtime, size, SHA-256 content checksum)
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "filesystem.h"

namespace Util {

/**
 * Records what was on disk for a file at a point in time: modification time (at the file system's full resolution),
 * byte size, and SHA-256 checksum of the content.
 *
 * Used to detect whether another program modified a notebook between opening/saving and the next save.
 */
struct FileFingerprint {
    fs::file_time_type mtime{};
    std::uintmax_t size = 0;
    std::string sha256;

    enum class Match {
        Unchanged,  ///< Same content (fast path when mtime & size match, or checksum matches after mtime-only touch)
        Changed,    ///< File exists on disk and its content differs
        Missing,    ///< File does not exist anymore
        Error       ///< File could not be inspected or read
    };

    struct Comparison {
        Match match = Match::Unchanged;
        fs::file_time_type diskMtime{};
        std::uintmax_t diskSize = 0;
    };

    /// Reads mtime, size, and SHA-256 checksum of `path` (following symlinks). Returns std::nullopt on error.
    [[nodiscard]] static std::optional<FileFingerprint> read(const fs::path& path);

    /// Computes the lowercase hex SHA-256 checksum of `path` (following symlinks). Empty string on read error.
    [[nodiscard]] static std::string computeChecksum(const fs::path& path);

    /**
     * Compares `path` on disk against this recorded fingerprint.
     * Computes the checksum only when mtime differs and size matches, keeping the unchanged path fast.
     */
    [[nodiscard]] Comparison compare(const fs::path& path) const;
};

}  // namespace Util
