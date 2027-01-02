#include "util/Json.h"

#include <algorithm>  // for adjacent_find, find_if, sort
#include <cerrno>     // for errno
#include <cmath>      // for isfinite
#include <cstdlib>    // for strtod
#include <utility>    // for move

#include <glib.h>  // for g_ascii_*, g_utf8_validate

namespace xoj::json {

namespace {
/// How many bytes from the start are valid UTF-8
size_t validUtf8Length(std::string_view s) {
    // g_utf8_validate stops at a NUL byte and reports it as invalid: those are fine here
    size_t begin = 0;
    while (begin < s.size()) {
        const size_t end = std::min(s.find('\0', begin), s.size());
        const char* stopped = nullptr;
        if (!g_utf8_validate(s.data() + begin, static_cast<gssize>(end - begin), &stopped)) {
            return static_cast<size_t>(stopped - s.data());
        }
        begin = end + 1;
    }
    return s.size();
}
}  // namespace

bool isUtf8(std::string_view s) { return validUtf8Length(s) == s.size(); }

namespace {

bool uniqueNames(const Object& object) {
    std::vector<std::string_view> names;
    names.reserve(object.size());
    for (const Member& member: object) {
        names.emplace_back(member.name);
    }
    std::sort(names.begin(), names.end());
    return std::adjacent_find(names.begin(), names.end()) == names.end();
}

class Parser {
public:
    Parser(std::string_view text, const Limits& limits):
            text(text),
            valuesLeft(limits.values),
            maxDepth(limits.depth),
            replaceHalf(limits.halfPairs == HalfPairs::REPLACE) {}

    size_t parsedValues() const { return valuesCount; }

    bool parseDocument(Value& out) {
        if (!isUtf8(text)) {
            pos = validUtf8Length(text);
            return fail("the text is not valid UTF-8");
        }
        skipSpace();
        if (!parseValue(out, 0)) {
            return false;
        }
        skipSpace();
        return pos == text.size() || fail("something follows the value");
    }

    std::string error;

private:
    bool fail(const char* what) {
        if (error.empty()) {
            error = std::string(what) + " at byte " + std::to_string(pos + 1);
        }
        return false;
    }

    bool atEnd() const { return pos >= text.size(); }
    char peek() const { return atEnd() ? '\0' : text[pos]; }
    bool take(char c) {
        if (peek() != c || atEnd()) {
            return false;
        }
        ++pos;
        return true;
    }
    bool takeWord(std::string_view word) {
        if (text.substr(pos, word.size()) != word) {
            return false;
        }
        pos += word.size();
        return true;
    }
    void skipSpace() {
        while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') {
            ++pos;
        }
    }

    bool parseValue(Value& out, size_t depth) {
        if (valuesLeft == 0) {
            return fail("there are too many values");
        }
        --valuesLeft;
        ++valuesCount;
        switch (peek()) {
            case '{':
                return parseObject(out, depth + 1);
            case '[':
                return parseArray(out, depth + 1);
            case '"': {
                std::string s;
                if (!parseString(s)) {
                    return false;
                }
                out.data = std::move(s);
                return true;
            }
            case 't':
                out.data = true;
                return takeWord("true") || fail("a value was expected");
            case 'f':
                out.data = false;
                return takeWord("false") || fail("a value was expected");
            case 'n':
                out.data = nullptr;
                return takeWord("null") || fail("a value was expected");
            default:
                return parseNumber(out);
        }
    }

    bool parseObject(Value& out, size_t depth) {
        if (depth > maxDepth) {
            return fail("nested too deeply");
        }
        ++pos;
        Object object;
        skipSpace();
        if (!take('}')) {
            do {
                skipSpace();
                Member member;
                if (peek() != '"') {
                    return fail("a name was expected");
                }
                if (!parseString(member.name)) {
                    return false;
                }
                skipSpace();
                if (!take(':')) {
                    return fail("\":\" was expected");
                }
                skipSpace();
                if (!parseValue(member.value, depth)) {
                    return false;
                }
                object.push_back(std::move(member));
                skipSpace();
            } while (take(','));
            if (!take('}')) {
                return fail("\",\" or \"}\" was expected");
            }
        }
        if (!uniqueNames(object)) {
            return fail("a name is there twice");
        }
        out.data = std::move(object);
        return true;
    }

    bool parseArray(Value& out, size_t depth) {
        if (depth > maxDepth) {
            return fail("nested too deeply");
        }
        ++pos;
        Array array;
        skipSpace();
        if (!take(']')) {
            do {
                skipSpace();
                Value element;
                if (!parseValue(element, depth)) {
                    return false;
                }
                array.push_back(std::move(element));
                skipSpace();
            } while (take(','));
            if (!take(']')) {
                return fail("\",\" or \"]\" was expected");
            }
        }
        out.data = std::move(array);
        return true;
    }

    bool parseHex4(unsigned& code) {
        code = 0;
        for (int i = 0; i < 4; ++i) {
            const int digit = atEnd() ? -1 : g_ascii_xdigit_value(text[pos]);
            if (digit < 0) {
                return fail("four hexadecimal digits were expected");
            }
            code = code * 16 + static_cast<unsigned>(digit);
            ++pos;
        }
        return true;
    }

    bool parseEscape(std::string& out) {
        const char c = peek();
        ++pos;
        switch (c) {
            case '"':
            case '\\':
            case '/':
                out += c;
                return true;
            case 'b':
                out += '\b';
                return true;
            case 'f':
                out += '\f';
                return true;
            case 'n':
                out += '\n';
                return true;
            case 'r':
                out += '\r';
                return true;
            case 't':
                out += '\t';
                return true;
            case 'u':
                break;
            default:
                return fail("an unknown escape");
        }
        unsigned code = 0;
        if (!parseHex4(code)) {
            return false;
        }
        if (code >= 0xD800 && code <= 0xDBFF) {
            const size_t after = pos;
            unsigned low = 0;
            if (takeWord("\\u") && !parseHex4(low)) {
                return false;
            }
            if (low >= 0xDC00 && low <= 0xDFFF) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            } else if (replaceHalf) {
                pos = after;  // What follows stands for itself
                code = 0xFFFD;
            } else {
                return fail("half a surrogate pair");
            }
        } else if (code >= 0xDC00 && code <= 0xDFFF) {
            if (!replaceHalf) {
                return fail("half a surrogate pair");
            }
            code = 0xFFFD;
        }
        char buffer[6];
        out.append(buffer, static_cast<size_t>(g_unichar_to_utf8(code, buffer)));
        return true;
    }

    /// At the opening quote
    bool parseString(std::string& out) {
        ++pos;
        while (!atEnd()) {
            const char c = text[pos++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return fail("a control character in a string");
            }
            if (c != '\\') {
                out += c;
            } else if (!parseEscape(out)) {
                return false;
            }
        }
        return fail("a string which does not end");
    }

    bool digits() {
        const size_t begin = pos;
        while (g_ascii_isdigit(peek())) {
            ++pos;
        }
        return pos > begin;
    }

    bool parseNumber(Value& out) {
        const size_t begin = pos;
        take('-');
        if (!take('0') && !digits()) {
            return fail("a value was expected");
        }
        bool whole = true;
        if (take('.')) {
            whole = false;
            if (!digits()) {
                return fail("digits were expected");
            }
        }
        if (take('e') || take('E')) {
            whole = false;
            if (!take('+')) {
                take('-');
            }
            if (!digits()) {
                return fail("digits were expected");
            }
        }
        const std::string number(text.substr(begin, pos - begin));
        if (whole) {
            errno = 0;
            const gint64 value = g_ascii_strtoll(number.c_str(), nullptr, 10);
            if (errno != ERANGE) {
                out.data = static_cast<int64_t>(value);
                return true;
            }
        }
        // Independent of the locale. Too small a number gives 0 or a tiny one, which is fine
        const double value = g_ascii_strtod(number.c_str(), nullptr);
        if (!std::isfinite(value)) {
            return fail("a number which is too large");
        }
        out.data = value;
        return true;
    }

    std::string_view text;
    size_t pos = 0;
    size_t valuesLeft;
    size_t valuesCount = 0;
    size_t maxDepth;
    bool replaceHalf;
};

void writeString(std::string& out, std::string_view s) {
    static constexpr char HEX[] = "0123456789abcdef";
    auto escape = [&out](unsigned code) {
        out += "\\u";
        for (int shift = 12; shift >= 0; shift -= 4) {
            out += HEX[(code >> shift) & 0xF];
        }
    };
    out += '"';
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            escape(c);
        } else if (c == 0xEF && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xBF &&
                   static_cast<unsigned char>(s[i + 2]) >= 0xBE) {
            escape(static_cast<unsigned char>(s[i + 2]) == 0xBE ? 0xFFFE : 0xFFFF);
            i += 2;
        } else {
            out += static_cast<char>(c);
        }
    }
    out += '"';
}

/// The shortest of 15 to 17 digits which gives the same number again
std::string formatDouble(double value) {
    char buffer[G_ASCII_DTOSTR_BUF_SIZE];
    for (const char* format: {"%.15g", "%.16g", "%.17g"}) {
        g_ascii_formatd(buffer, sizeof(buffer), format, value);
        if (g_ascii_strtod(buffer, nullptr) == value) {
            break;
        }
    }
    std::string text = buffer;
    // Some C libraries write three digits of an exponent, others two: without leading zeros all write the same
    if (const size_t e = text.find('e'); e != std::string::npos) {
        const size_t digit = e + 2;  // After the sign
        while (digit + 1 < text.size() && text[digit] == '0') {
            text.erase(digit, 1);
        }
    } else if (text.find('.') == std::string::npos) {
        text += ".0";
    }
    return text;
}

bool writeValue(std::string& out, const Value& value, size_t depth, size_t maxDepth) {
    if (std::holds_alternative<std::nullptr_t>(value.data)) {
        out += "null";
    } else if (const auto* b = std::get_if<bool>(&value.data)) {
        out += *b ? "true" : "false";
    } else if (const auto* i = std::get_if<int64_t>(&value.data)) {
        out += std::to_string(*i);
    } else if (const auto* d = std::get_if<double>(&value.data)) {
        if (!std::isfinite(*d)) {
            return false;
        }
        out += formatDouble(*d);
    } else if (const auto* s = std::get_if<std::string>(&value.data)) {
        if (!isUtf8(*s)) {
            return false;
        }
        writeString(out, *s);
    } else if (const auto* array = std::get_if<Array>(&value.data)) {
        if (depth >= maxDepth) {
            return false;
        }
        out += '[';
        for (const Value& element: *array) {
            if (&element != &array->front()) {
                out += ',';
            }
            if (!writeValue(out, element, depth + 1, maxDepth)) {
                return false;
            }
        }
        out += ']';
    } else {
        const Object& object = std::get<Object>(value.data);
        if (depth >= maxDepth || !uniqueNames(object)) {
            return false;
        }
        out += '{';
        for (const Member& member: object) {
            if (&member != &object.front()) {
                out += ',';
            }
            if (!isUtf8(member.name)) {
                return false;
            }
            writeString(out, member.name);
            out += ':';
            if (!writeValue(out, member.value, depth + 1, maxDepth)) {
                return false;
            }
        }
        out += '}';
    }
    return true;
}

}  // namespace

std::optional<Value> parse(std::string_view text, std::string* error, const Limits& limits, size_t* valuesParsed) {
    Parser parser(text, limits);
    Value value;
    const bool ok = parser.parseDocument(value);
    if (valuesParsed) {
        *valuesParsed = parser.parsedValues();
    }
    if (!ok) {
        if (error) {
            *error = parser.error;
        }
        return std::nullopt;
    }
    return value;
}

std::optional<std::string> write(const Value& value, size_t maxDepth) {
    std::string out;
    if (!writeValue(out, value, 0, maxDepth)) {
        return std::nullopt;
    }
    return out;
}

const Value* find(const Object& object, std::string_view name) {
    const auto it = std::find_if(object.begin(), object.end(), [name](const auto& m) { return m.name == name; });
    return it == object.end() ? nullptr : &it->value;
}

}  // namespace xoj::json
