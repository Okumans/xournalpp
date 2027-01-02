/*
 * Xournal++
 *
 * JSON (RFC 8259), strict: for data which is stored and must be read the same way on every system and in every locale
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t, nullptr_t
#include <cstdint>      // for int64_t
#include <optional>     // for optional
#include <string>       // for string
#include <string_view>  // for string_view
#include <variant>      // for variant
#include <vector>       // for vector

namespace xoj::json {

/// How deep arrays and objects may be nested: `[[1]]` has depth 2
inline constexpr size_t MAX_DEPTH = 32;
/// For parse(): as many values as a text of any size may hold
inline constexpr size_t NO_LIMIT = static_cast<size_t>(-1);

/// What parse() does with an escaped surrogate which has no partner. JavaScript writes them when it cuts a text
enum class HalfPairs { REFUSE, REPLACE };

/// What parse() accepts. What is kept in documents has the defaults: older versions must read it
struct Limits {
    size_t values = NO_LIMIT;
    size_t depth = MAX_DEPTH;
    HalfPairs halfPairs = HalfPairs::REFUSE;
};

struct Value;
struct Member;
using Array = std::vector<Value>;
/// The names are unique
using Object = std::vector<Member>;

struct Value {
    /// A number without fraction and exponent which fits is an int64_t, any other number a double
    std::variant<std::nullptr_t, bool, int64_t, double, std::string, Array, Object> data;
};

struct Member {
    std::string name;
    Value value;
};

/// The value of the member of this name, or nullptr
const Value* find(const Object& object, std::string_view name);

/// Whether it is valid UTF-8; unlike g_utf8_validate(), a NUL byte is allowed
bool isUtf8(std::string_view text);

/**
 * Reads one value, which may have white space around it and nothing else. Refused: anything which the standard does not
 * allow, invalid UTF-8, two members of the same name, a number which is too large for a double, more levels and
 * values than the limits allow, and an escaped surrogate which has no partner (which the limits may replace by U+FFFD).
 * @param error if given, gets what was wrong and where: the bytes are counted from 1
 * @param limits more values than these are for text of others, whose values would take many times its size
 * @param valuesParsed if given, gets the number of values parsed before succeeding or stopping
 */
std::optional<Value> parse(std::string_view text, std::string* error = nullptr, const Limits& limits = {},
                           size_t* valuesParsed = nullptr);

/**
 * Writes the value without white space. Members come in their order. All control characters and the two characters
 * which XML does not allow (U+FFFE, U+FFFF) are escaped, so that the result can be put in an XML attribute. A double
 * always has a fraction or an exponent, so it is read as a double again.
 * @return nothing for what parse() would refuse: invalid UTF-8, NaN, infinity, two members of the same name, more than
 *         maxDepth levels
 */
std::optional<std::string> write(const Value& value, size_t maxDepth = MAX_DEPTH);

}  // namespace xoj::json
