#include "util/BytesDelta.h"

#include <algorithm>  // for min
#include <bit>        // for bit_ceil, countr_zero
#include <cstring>    // for memcmp, memcpy

namespace xoj::util {

namespace {
/// Parts in common are found if they contain a whole block
constexpr size_t BLOCK = 128;
constexpr uint64_t FACTOR = 0x9E3779B97F4A7C15ULL;  ///< Any large odd number

uint64_t byteAt(std::string_view s, size_t i) { return static_cast<unsigned char>(s[i]) + 1U; }

/// A polynomial of the bytes of a block, which can be moved on by one byte
class RollingHash {
public:
    explicit RollingHash(std::string_view block) {
        for (size_t i = 0; i < BLOCK; ++i) {
            value = value * FACTOR + byteAt(block, i);
            if (i > 0) {
                highest *= FACTOR;
            }
        }
    }
    void roll(uint64_t out, uint64_t in) { value = (value - out * highest) * FACTOR + in; }
    /// The upper bits depend on all of the bytes
    size_t slot(int bits) const { return static_cast<size_t>((value ^ (value >> 29U)) * FACTOR >> (64 - bits)); }

private:
    uint64_t value = 0;
    uint64_t highest = 1;
};

uint64_t hashOf(std::string_view s) {
    uint64_t hash = s.size();
    size_t i = 0;
    for (; i + sizeof(uint64_t) <= s.size(); i += sizeof(uint64_t)) {
        uint64_t word = 0;
        std::memcpy(&word, s.data() + i, sizeof(word));
        hash = (hash ^ word) * FACTOR;
        hash ^= hash >> 32U;
    }
    for (; i < s.size(); ++i) {
        hash = (hash ^ byteAt(s, i)) * FACTOR;
    }
    return hash;
}

size_t commonPrefix(std::string_view a, std::string_view b) {
    const size_t n = std::min(a.size(), b.size());
    size_t i = 0;
    constexpr size_t CHUNK = 256;
    while (i + CHUNK <= n && std::memcmp(a.data() + i, b.data() + i, CHUNK) == 0) {
        i += CHUNK;
    }
    while (i < n && a[i] == b[i]) {
        ++i;
    }
    return i;
}
}  // namespace

auto BytesDelta::between(std::string_view from, std::string_view to) -> BytesDelta {
    BytesDelta res;
    res.fromSize = from.size();
    res.toSize = to.size();
    res.fromHash = hashOf(from);

    // Where the blocks of `from` start, by their hash. The first block wins a slot: the check below sorts out the rest.
    const size_t blocks = from.size() / BLOCK;
    const size_t slots = std::bit_ceil(blocks * 2 + 2);
    const int bits = std::countr_zero(slots);
    constexpr size_t NONE = static_cast<size_t>(-1);
    std::vector<size_t> starts(slots, NONE);
    for (size_t b = 0; b < blocks; ++b) {
        auto& start = starts[RollingHash(from.substr(b * BLOCK, BLOCK)).slot(bits)];
        if (start == NONE) {
            start = b * BLOCK;
        }
    }

    size_t done = 0;  // Up to here, `to` is covered by the steps
    auto addStep = [&](size_t copyTo, size_t copyFrom, size_t length) {
        res.literals.append(to.substr(done, copyTo - done));
        res.steps.push_back({copyTo - done, copyFrom, length});
        done = copyTo + length;
    };

    for (size_t pos = 0; blocks > 0 && pos + BLOCK <= to.size();) {
        RollingHash hash(to.substr(pos, BLOCK));
        bool found = false;
        while (true) {
            const size_t start = starts[hash.slot(bits)];
            if (start != NONE && std::memcmp(from.data() + start, to.data() + pos, BLOCK) == 0) {
                size_t before = 0;
                while (before < start && before < pos - done && from[start - before - 1] == to[pos - before - 1]) {
                    ++before;
                }
                const size_t length = before + BLOCK + commonPrefix(from.substr(start + BLOCK), to.substr(pos + BLOCK));
                addStep(pos - before, start - before, length);
                pos = done;
                found = true;
                break;
            }
            if (pos + BLOCK >= to.size()) {
                break;
            }
            hash.roll(byteAt(to, pos), byteAt(to, pos + BLOCK));
            ++pos;
        }
        if (!found) {
            break;
        }
    }
    addStep(to.size(), 0, 0);
    res.literals.shrink_to_fit();
    res.steps.shrink_to_fit();
    return res;
}

auto BytesDelta::apply(std::string_view from) const -> std::optional<std::string> {
    if (from.size() != this->fromSize || (!this->steps.empty() && hashOf(from) != this->fromHash)) {
        return std::nullopt;
    }
    std::string to;
    to.reserve(this->toSize);
    size_t literal = 0;
    for (const auto& step: this->steps) {
        to.append(this->literals, literal, step.literalLength);
        literal += step.literalLength;
        to.append(from.substr(step.copyOffset, step.copyLength));
    }
    return to;
}

auto BytesDelta::getCost() const -> size_t {
    return sizeof(*this) + this->literals.capacity() + this->steps.capacity() * sizeof(Step);
}

}  // namespace xoj::util
