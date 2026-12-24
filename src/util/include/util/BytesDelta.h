/*
 * Xournal++
 *
 * What to do to one block of bytes to get another one
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <cstdint>      // for uint64_t
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

namespace xoj::util {

/**
 * Keeps a version of a large file at hand without keeping the file: what both versions have in common, in whatever
 * order, is taken from the other one.
 */
class BytesDelta {
public:
    /// An empty delta: from nothing to nothing
    BytesDelta() = default;
    static BytesDelta between(std::string_view from, std::string_view to);

    /// @return The bytes given as `to`, or nullopt if `from` is not what was given to between()
    std::optional<std::string> apply(std::string_view from) const;

    /// The memory it takes, in bytes
    size_t getCost() const;

private:
    /// Some of the literal bytes, followed by a part of `from`
    struct Step {
        size_t literalLength;
        size_t copyOffset;
        size_t copyLength;
    };

    std::vector<Step> steps;
    std::string literals;
    size_t fromSize = 0;
    size_t toSize = 0;
    uint64_t fromHash = 0;
};

}  // namespace xoj::util
