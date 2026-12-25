#include "util/FileFingerprint.h"

#include <array>
#include <fstream>
#include <system_error>

#include <glib.h>

namespace Util {

auto FileFingerprint::computeChecksum(const fs::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return {};
    }

    GChecksum* checksum = g_checksum_new(G_CHECKSUM_SHA256);
    if (!checksum) {
        return {};
    }

    std::array<char, 65536> buffer{};
    while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount() > 0) {
        g_checksum_update(checksum, reinterpret_cast<const guchar*>(buffer.data()), static_cast<gssize>(in.gcount()));
    }
    if (in.bad()) {
        g_checksum_free(checksum);
        return {};
    }

    std::string hex = g_checksum_get_string(checksum);
    g_checksum_free(checksum);
    return hex;
}

auto FileFingerprint::read(const fs::path& path) -> std::optional<FileFingerprint> {
    if (path.empty()) {
        return std::nullopt;
    }

    std::error_code ec;
    const auto mtime = fs::last_write_time(path, ec);
    if (ec) {
        return std::nullopt;
    }
    const auto size = fs::file_size(path, ec);
    if (ec) {
        return std::nullopt;
    }

    std::string sha256 = computeChecksum(path);
    if (sha256.empty()) {
        return std::nullopt;
    }

    return FileFingerprint{mtime, size, std::move(sha256)};
}

auto FileFingerprint::compare(const fs::path& path) const -> Comparison {
    std::error_code ec;
    const auto diskMtime = fs::last_write_time(path, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) {
            return {Match::Missing, {}, 0};
        }
        return {Match::Error, {}, 0};
    }

    const auto diskSize = fs::file_size(path, ec);
    if (ec) {
        if (ec == std::errc::no_such_file_or_directory) {
            return {Match::Missing, {}, 0};
        }
        return {Match::Error, {}, 0};
    }

    // Fast path: full-resolution mtime and size both match -> skip checksum
    if (diskMtime == this->mtime && diskSize == this->size) {
        return {Match::Unchanged, diskMtime, diskSize};
    }

    // Different byte count means the content differs
    if (diskSize != this->size) {
        return {Match::Changed, diskMtime, diskSize};
    }

    // Same size with a different mtime (e.g. touch/sync/copy): compare content checksum
    const std::string diskSha256 = computeChecksum(path);
    if (diskSha256.empty()) {
        std::error_code existsEc;
        if (!fs::exists(path, existsEc) && !existsEc) {
            return {Match::Missing, {}, 0};
        }
        return {Match::Error, diskMtime, diskSize};
    }

    if (diskSha256 == this->sha256) {
        return {Match::Unchanged, diskMtime, diskSize};
    }
    return {Match::Changed, diskMtime, diskSize};
}

}  // namespace Util
