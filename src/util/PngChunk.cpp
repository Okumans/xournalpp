#include "util/PngChunk.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

#include <zlib.h>

namespace xoj::png {

namespace {

constexpr std::string_view PNG_SIGNATURE{"\x89PNG\r\n\x1a\n", 8};
constexpr uint32_t MAX_CHUNK_LENGTH = 0x7fffffffU;
constexpr size_t CHUNK_OVERHEAD = 12;  ///< 4-byte length + 4-byte type + 4-byte CRC
constexpr size_t IHDR_DATA_LENGTH = 13;

uint32_t readBE32(const char* p) {
    const auto* u = reinterpret_cast<const uint8_t*>(p);
    return (static_cast<uint32_t>(u[0]) << 24) | (static_cast<uint32_t>(u[1]) << 16) |
           (static_cast<uint32_t>(u[2]) << 8) | static_cast<uint32_t>(u[3]);
}

void appendBE32(std::string& out, uint32_t v) {
    out.push_back(static_cast<char>((v >> 24) & 0xffU));
    out.push_back(static_cast<char>((v >> 16) & 0xffU));
    out.push_back(static_cast<char>((v >> 8) & 0xffU));
    out.push_back(static_cast<char>(v & 0xffU));
}

uint32_t chunkCrc(std::string_view type, std::string_view data) {
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, reinterpret_cast<const Bytef*>(type.data()), static_cast<uInt>(type.size()));
    size_t offset = 0;
    while (offset < data.size()) {
        const auto step = static_cast<uInt>(std::min<size_t>(data.size() - offset, 0x40000000U));
        crc = crc32(crc, reinterpret_cast<const Bytef*>(data.data() + offset), step);
        offset += step;
    }
    return static_cast<uint32_t>(crc);
}

struct ChunkView {
    size_t offset = 0;  ///< Start of chunk in `png` (at length field)
    size_t totalSize = 0;
    std::string_view type;
    std::string_view data;
    uint32_t storedCrc = 0;
};

/// Reads the chunk starting at `pos` and advances `pos` past it. Returns false on truncated or invalid framing.
bool nextChunk(std::string_view png, size_t& pos, ChunkView& chunk) {
    if (pos > png.size() || png.size() - pos < CHUNK_OVERHEAD) {
        return false;
    }
    const uint32_t length = readBE32(png.data() + pos);
    if (length > MAX_CHUNK_LENGTH || length > png.size() - pos - CHUNK_OVERHEAD) {
        return false;
    }
    chunk.offset = pos;
    chunk.totalSize = CHUNK_OVERHEAD + static_cast<size_t>(length);
    chunk.type = png.substr(pos + 4, 4);
    chunk.data = png.substr(pos + 8, length);
    chunk.storedCrc = readBE32(png.data() + pos + 8 + length);
    pos += chunk.totalSize;
    return true;
}

bool validHeader(std::string_view png, size_t& afterIhdr) {
    if (png.size() < PNG_SIGNATURE.size() || png.substr(0, PNG_SIGNATURE.size()) != PNG_SIGNATURE) {
        return false;
    }
    size_t pos = PNG_SIGNATURE.size();
    ChunkView ihdr;
    if (!nextChunk(png, pos, ihdr) || ihdr.type != "IHDR" || ihdr.data.size() != IHDR_DATA_LENGTH) {
        return false;
    }
    if (chunkCrc(ihdr.type, ihdr.data) != ihdr.storedCrc) {
        return false;
    }
    afterIhdr = pos;
    return true;
}

void appendChunk(std::string& out, std::string_view name, std::string_view data) {
    appendBE32(out, static_cast<uint32_t>(data.size()));
    out.append(name.data(), name.size());
    out.append(data.data(), data.size());
    appendBE32(out, chunkCrc(name, data));
}

}  // namespace

bool isValidChunkName(std::string_view name) {
    if (name.size() != 4) {
        return false;
    }
    for (const char c: name) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))) {
            return false;
        }
    }
    return true;
}

std::optional<std::string_view> findChunk(std::string_view png, std::string_view name) {
    size_t pos = 0;
    if (!isValidChunkName(name) || !validHeader(png, pos)) {
        return std::nullopt;
    }
    std::optional<std::string_view> found;
    bool sawIend = false;
    while (pos < png.size()) {
        ChunkView chunk;
        if (!nextChunk(png, pos, chunk)) {
            return std::nullopt;
        }
        if (chunk.type == name) {
            if (found || chunkCrc(chunk.type, chunk.data) != chunk.storedCrc) {
                return std::nullopt;
            }
            found = chunk.data;
        }
        if (chunk.type == "IEND") {
            if (!chunk.data.empty() || chunkCrc(chunk.type, chunk.data) != chunk.storedCrc) {
                return std::nullopt;
            }
            sawIend = true;
            break;
        }
    }
    return sawIend ? found : std::nullopt;
}

std::optional<std::string> insertChunk(std::string_view png, std::string_view name, std::string_view data) {
    size_t afterIhdr = 0;
    if (!isValidChunkName(name) || name == "IHDR" || name == "IEND" || data.size() > MAX_CHUNK_LENGTH ||
        !validHeader(png, afterIhdr)) {
        return std::nullopt;
    }
    // Validate framing up to IEND and compute exact output size
    size_t pos = afterIhdr;
    bool sawIend = false;
    size_t keptBytes = afterIhdr;
    while (pos < png.size()) {
        ChunkView chunk;
        if (!nextChunk(png, pos, chunk)) {
            return std::nullopt;
        }
        if (chunk.type != name) {
            keptBytes += chunk.totalSize;
        }
        if (chunk.type == "IEND") {
            if (!chunk.data.empty() || chunkCrc(chunk.type, chunk.data) != chunk.storedCrc) {
                return std::nullopt;
            }
            sawIend = true;
            break;
        }
    }
    if (!sawIend) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(keptBytes + CHUNK_OVERHEAD + data.size());
    out.append(png.data(), afterIhdr);
    appendChunk(out, name, data);
    pos = afterIhdr;
    while (pos < png.size()) {
        ChunkView chunk;
        nextChunk(png, pos, chunk);
        if (chunk.type != name) {
            out.append(png.data() + chunk.offset, chunk.totalSize);
        }
        if (chunk.type == "IEND") {
            break;
        }
    }
    return out;
}

std::optional<std::string> removeChunk(std::string_view png, std::string_view name) {
    size_t afterIhdr = 0;
    if (!isValidChunkName(name) || name == "IHDR" || name == "IEND" || !validHeader(png, afterIhdr)) {
        return std::nullopt;
    }
    size_t pos = afterIhdr;
    bool sawIend = false;
    bool hadTarget = false;
    size_t keptBytes = afterIhdr;
    while (pos < png.size()) {
        ChunkView chunk;
        if (!nextChunk(png, pos, chunk)) {
            return std::nullopt;
        }
        if (chunk.type == name) {
            hadTarget = true;
        } else {
            keptBytes += chunk.totalSize;
        }
        if (chunk.type == "IEND") {
            if (!chunk.data.empty() || chunkCrc(chunk.type, chunk.data) != chunk.storedCrc) {
                return std::nullopt;
            }
            sawIend = true;
            break;
        }
    }
    if (!sawIend || !hadTarget) {
        return std::nullopt;
    }
    std::string out;
    out.reserve(keptBytes);
    out.append(png.data(), afterIhdr);
    pos = afterIhdr;
    while (pos < png.size()) {
        ChunkView chunk;
        nextChunk(png, pos, chunk);
        if (chunk.type != name) {
            out.append(png.data() + chunk.offset, chunk.totalSize);
        }
        if (chunk.type == "IEND") {
            break;
        }
    }
    return out;
}

}  // namespace xoj::png
