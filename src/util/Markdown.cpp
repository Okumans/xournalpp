/*
 * Xournal++
 *
 * The small part of Markdown which is shown formatted
 *
 * @license GNU GPLv2 or later
 */

#include "util/Markdown.h"

#include <algorithm>  // for min, find
#include <memory>     // for unique_ptr
#include <optional>   // for optional
#include <utility>    // for move

#include <glib.h>  // for g_utf8_make_valid, g_markup_escape_text

namespace xoj::markdown {
namespace {

constexpr auto npos = std::string_view::npos;
/// Of an address of a link; a longer one is no link
constexpr size_t MAX_ADDRESS = 2000;
constexpr const char* CODE_SPAN = "<span font_family=\"monospace\" size=\"90%\" background=\"#888888\" "
                                  "background_alpha=\"20%\">";

/// Valid UTF-8 without control characters but line breaks and tabs
std::string clean(std::string_view given) {
    const std::unique_ptr<char, decltype(&g_free)> valid(
            g_utf8_make_valid(given.data(), static_cast<gssize>(given.size())), g_free);
    std::string text;
    text.reserve(given.size());
    for (const char* c = valid.get(); *c; ++c) {
        const auto byte = static_cast<unsigned char>(*c);
        if (byte == '\r' && c[1] != '\n') {
            text += '\n';  // A line end of its own
        } else if ((byte >= 0x20 && byte != 0x7F) || byte == '\n' || byte == '\t') {
            text += *c;
        }
    }
    return text;
}

void escape(std::string& out, std::string_view text) {
    for (const char c: text) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&apos;";
                break;
            default:
                out += c;
        }
    }
}

// ------------------------------------------------------------------------------------------------- inline

enum class Mark { BOLD_STARS, ITALIC_STAR, BOLD_LINES, ITALIC_LINE };
bool isBold(Mark m) { return m == Mark::BOLD_STARS || m == Mark::BOLD_LINES; }

struct Token {
    enum class Type { TEXT, CODE, MARK_OPEN, MARK_CLOSE, MARK_AS_WRITTEN };
    Type type;
    std::string_view text;
    Mark mark{};
};

bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\0'; }
bool isAsciiAlnum(char c) { return g_ascii_isalnum(c); }

/// The paragraph as tokens. Each letter is looked at a bounded number of times
class Inline {
public:
    Inline(std::string_view line, bool open): line(line), open(open) {
        findBackticks();
        scan(0, line.size(), true);
        // What was opened and not closed: as written, or, while more is to come, as if it were closed
        if (open) {
            while (!openers.empty()) {
                const Mark mark = tokens[openers.back()].mark;
                openers.pop_back();
                tokens.push_back({Token::Type::MARK_CLOSE, {}, mark});
            }
        }
    }

    std::string markup() const {
        std::string out;
        out.reserve(line.size() + 16);
        for (const Token& t: tokens) {
            switch (t.type) {
                case Token::Type::TEXT:
                case Token::Type::MARK_AS_WRITTEN:
                    escape(out, t.text);
                    break;
                case Token::Type::CODE:
                    out += CODE_SPAN;
                    escape(out, t.text);
                    out += "</span>";
                    break;
                case Token::Type::MARK_OPEN:
                    out += isBold(t.mark) ? "<b>" : "<i>";
                    break;
                case Token::Type::MARK_CLOSE:
                    out += isBold(t.mark) ? "</b>" : "</i>";
                    break;
            }
        }
        return out;
    }

private:
    struct Run {
        size_t at, length;
        size_t next;  ///< The run of the same length after this one, or npos
    };
    void findBackticks() {
        for (size_t i = line.find('`'); i != npos; i = line.find('`', i)) {
            const size_t end = std::min(line.find_first_not_of('`', i), line.size());
            runs.push_back({i, end - i, npos});
            i = end;
        }
        // From the end: the last run seen of each length
        std::vector<std::pair<size_t, size_t>> last;  // length, index in runs
        for (size_t n = runs.size(); n-- > 0;) {
            const auto found =
                    std::find_if(last.begin(), last.end(), [&](const auto& l) { return l.first == runs[n].length; });
            if (found != last.end()) {
                runs[n].next = found->second;
                found->second = n;
            } else if (last.size() < 16) {  // More lengths than anyone writes
                last.emplace_back(runs[n].length, n);
            }
        }
    }

    void text(size_t from, size_t to) {
        if (to > from) {
            tokens.push_back({Token::Type::TEXT, line.substr(from, to - from)});
        }
    }

    void scan(size_t from, size_t to, bool links) {
        size_t plain = from;
        size_t i = from;
        while (i < to) {
            const char c = line[i];
            if (c == '\\' && i + 1 < to && g_ascii_ispunct(line[i + 1])) {
                text(plain, i);
                plain = i + 1;
                i += 2;
            } else if (c == '`') {
                text(plain, i);
                i = plain = code(i, to);
            } else if (c == '*' || c == '_') {
                text(plain, i);
                i = plain = marks(i, to);
            } else if (c == '[' && links && (i == 0 || line[i - 1] != '!')) {
                const size_t end = link(i, to, plain);
                if (end != npos) {
                    i = plain = end;
                } else {
                    ++i;
                }
            } else {
                ++i;
            }
        }
        text(plain, to);
    }

    /// @return where to go on
    size_t code(size_t at, size_t to) {
        while (nextRun < runs.size() && runs[nextRun].at < at) {
            ++nextRun;
        }
        // Not the start of a run: a backslash has taken its first backtick
        if (nextRun >= runs.size() || runs[nextRun].at != at) {
            const size_t end = std::min(line.find_first_not_of('`', at), to);
            text(at, end);
            return end;
        }
        const Run& run = runs[nextRun];
        const size_t start = at + run.length;
        size_t stop, after;
        if (run.next != npos && runs[run.next].at + run.length <= to) {
            stop = runs[run.next].at;
            after = stop + run.length;
        } else if (open && to == line.size() && start < to) {
            stop = after = to;
        } else {
            text(at, start);
            return start;
        }
        std::string_view inside = line.substr(start, stop - start);
        // One space at each end belongs to the marks, so that a backtick can stand inside
        if (inside.size() > 2 && inside.front() == ' ' && inside.back() == ' ') {
            inside = inside.substr(1, inside.size() - 2);
        }
        tokens.push_back({Token::Type::CODE, inside});
        return after;
    }

    size_t marks(size_t at, size_t to) {
        const char c = line[at];
        size_t end = at;
        while (end < to && line[end] == c) {
            ++end;
        }
        const size_t length = end - at;
        const char before = at > 0 ? line[at - 1] : '\0';
        const char after = end < line.size() ? line[end] : '\0';
        const bool canOpen = !isSpace(after);
        const bool canClose = !isSpace(before);
        if (length > 3) {
            text(at, end);
            return end;
        }
        const Mark bold = c == '*' ? Mark::BOLD_STARS : Mark::BOLD_LINES;
        const Mark italic = c == '*' ? Mark::ITALIC_STAR : Mark::ITALIC_LINE;
        const auto one = [&](Mark m, std::string_view written) {
            // Inside of a word of Latin letters nothing begins: a*b, snake_case
            const bool insideWord = isAsciiAlnum(before) && isAsciiAlnum(after);
            const bool opens = canOpen && !(c == '_' && isAsciiAlnum(before)) && !(!isBold(m) && insideWord);
            const bool closes = canClose && !(c == '_' && isAsciiAlnum(after));
            const auto found =
                    std::find_if(openers.rbegin(), openers.rend(), [&](size_t t) { return tokens[t].mark == m; });
            if (closes && found != openers.rend()) {
                // What was opened inside of it and not closed stays as written
                for (auto inner = found.base(); inner != openers.end(); ++inner) {
                    tokens[*inner].type = Token::Type::MARK_AS_WRITTEN;
                }
                openers.erase(found.base(), openers.end());
                tokens[openers.back()].type = Token::Type::MARK_OPEN;
                openers.pop_back();
                tokens.push_back({Token::Type::MARK_CLOSE, written, m});
            } else if (opens && openers.size() < MAX_NESTING) {
                openers.push_back(tokens.size());
                // While more is to come, an open mark counts; else it is decided by the one which closes it
                tokens.push_back({open ? Token::Type::MARK_OPEN : Token::Type::MARK_AS_WRITTEN, written, m});
            } else {
                tokens.push_back({Token::Type::TEXT, written});
            }
        };
        if (length == 1) {
            one(italic, line.substr(at, 1));
        } else if (length == 2) {
            one(bold, line.substr(at, 2));
        } else if (!openers.empty() && tokens[openers.back()].mark == italic) {
            one(italic, line.substr(at, 1));  // The one opened last closes first
            one(bold, line.substr(at + 1, 2));
        } else {
            one(bold, line.substr(at, 2));
            one(italic, line.substr(at + 2, 1));
        }
        return end;
    }

    /// The text without the marks which turn its direction (U+202A to 202E, U+2066 to 2069): an address could show
    /// itself as another one
    void inOrder(std::string_view address) {
        size_t from = 0;
        for (size_t i = 0; i + 2 < address.size(); ++i) {
            const auto a = static_cast<unsigned char>(address[i]), b = static_cast<unsigned char>(address[i + 1]),
                       c = static_cast<unsigned char>(address[i + 2]);
            if (a == 0xE2 && ((b == 0x80 && c >= 0xAA && c <= 0xAE) || (b == 0x81 && c >= 0xA6 && c <= 0xA9))) {
                tokens.push_back({Token::Type::TEXT, address.substr(from, i - from)});
                from = i + 3;
                i += 2;
            }
        }
        tokens.push_back({Token::Type::TEXT, address.substr(from)});
    }

    /// "[words](address)": the words, and the address behind them. @return where to go on, or npos if it is no link
    size_t link(size_t at, size_t to, size_t plain) {
        // Neither part holds a "[", so that no letter is searched twice
        const size_t close = line.find_first_of("[]", at + 1);
        if (close == npos || close >= to || line[close] != ']' || close == at + 1 || close + 1 >= to ||
            line[close + 1] != '(') {
            return npos;
        }
        size_t end = close + 2;
        int depth = 0;
        for (; end < to && end - close < MAX_ADDRESS; ++end) {
            const char c = line[end];
            if (isSpace(c) || c == '[') {
                return npos;
            }
            if (c == '(') {
                ++depth;
            } else if (c == ')' && depth-- == 0) {
                break;
            }
        }
        const bool closed = end < to && line[end] == ')';
        if (!closed && !(open && end == line.size())) {
            return npos;
        }
        const std::string_view words = line.substr(at + 1, close - at - 1);
        const std::string_view address = line.substr(close + 2, end - close - 2);
        text(plain, at);
        scan(at + 1, close, false);
        if (words != address && !address.empty()) {
            tokens.push_back({Token::Type::TEXT, " ("});
            inOrder(address);
            if (closed) {
                tokens.push_back({Token::Type::TEXT, ")"});
            }
        }
        return closed ? end + 1 : end;
    }

    const std::string_view line;
    const bool open;
    std::vector<Token> tokens;
    std::vector<size_t> openers;  ///< Indices in tokens
    std::vector<Run> runs;        ///< Of backticks
    size_t nextRun = 0;
};

// ------------------------------------------------------------------------------------------------- blocks

std::string_view trimmed(std::string_view s) {
    const size_t start = s.find_first_not_of(" \t");
    if (start == npos) {
        return {};
    }
    return s.substr(start, s.find_last_not_of(" \t") - start + 1);
}

/// A line of a fence: at least three of "`" or "~"
size_t fenceLength(std::string_view rest) {
    if (rest.empty() || (rest[0] != '`' && rest[0] != '~')) {
        return 0;
    }
    const size_t length = std::min(rest.find_first_not_of(rest[0]), rest.size());
    return length >= 3 ? length : 0;
}

/// Whether what follows an opening fence is at most one word, such as the language. Else the line is text: what is
/// behind a fence is not shown. "```a```" is code in a line
bool isFenceInfo(std::string_view info) {
    const size_t start = info.find_first_not_of(" \t");
    if (start == npos) {
        return true;
    }
    info = info.substr(start, info.find_last_not_of(" \t") - start + 1);
    return info.find_first_of(" \t`~") == npos;
}

struct Item {
    std::string mark;
    std::string_view text;
};
std::optional<Item> itemOf(std::string_view rest) {
    if (rest.size() >= 2 && (rest[0] == '-' || rest[0] == '*' || rest[0] == '+') && rest[1] == ' ') {
        return Item{"\u2022", trimmed(rest.substr(2))};
    }
    const size_t digits = std::min(rest.find_first_not_of("0123456789"), rest.size());
    if (digits > 0 && digits <= 3 && rest.size() > digits + 1 && (rest[digits] == '.' || rest[digits] == ')') &&
        rest[digits + 1] == ' ') {
        return Item{std::string(rest.substr(0, digits + 1)), trimmed(rest.substr(digits + 2))};
    }
    return std::nullopt;
}

/// A last line which may become a heading, a list, a fence or a mark when more comes
bool isBeginning(std::string_view rest) {
    rest = trimmed(rest);
    if (rest.empty()) {
        return true;
    }
    for (const char mark: {'#', '`', '~', '-', '*', '_', '+'}) {
        if (rest.find_first_not_of(mark) == npos) {
            return true;
        }
    }
    const size_t digits = std::min(rest.find_first_not_of("0123456789"), rest.size());
    return digits > 0 && digits <= 3 && (digits == rest.size() || (digits + 1 == rest.size() && rest[digits] == '.'));
}

class Reader {
public:
    Reader(std::string_view text, bool open): text(text), open(open) {}

    std::vector<Part> read() {
        size_t at = 0;
        while (at < text.size()) {
            if (parts.size() >= MAX_PARTS) {
                rest(at);
                break;
            }
            const size_t end = std::min(text.find('\n', at), text.size());
            line(text.substr(at, end - at), end == text.size() && open);
            at = end + 1;
        }
        finish(open);
        return std::move(parts);
    }

private:
    /// Too many parts: what is left is shown as it is written
    void rest(size_t at) {
        finish(false);
        fence = 0;
        parts.push_back(plain(text.substr(at)));
    }

    /// @param last whether more of this line is to come
    void line(std::string_view line, bool last) {
        const size_t indent = std::min(line.find_first_not_of(' '), line.size());
        const std::string_view rest = line.substr(indent);

        if (fence) {
            const size_t closing = fenceLength(rest);
            if (closing >= fence && rest[0] == fenceMark && trimmed(rest.substr(closing)).empty()) {
                fence = 0;
                finish(false);
            } else if (!(last && !rest.empty() && rest.find_first_not_of(fenceMark) == npos)) {
                // The indent of the fence does not belong to the code
                append(line.substr(std::min(indent, fenceIndent)));
            }
            return;
        }
        if (const size_t length = fenceLength(rest); length && isFenceInfo(rest.substr(length))) {
            finish(false);
            fence = length;
            fenceMark = rest[0];
            fenceIndent = indent;
            start(Part::Kind::CODE);
            return;
        }
        if (rest.find_first_not_of(" \t") == npos) {
            finish(false);
            return;
        }
        if (last && isBeginning(rest)) {
            return;
        }
        const size_t hashes = std::min(rest.find_first_not_of('#'), rest.size());
        if (hashes >= 1 && hashes <= 6 && hashes < rest.size() && rest[hashes] == ' ') {
            std::string_view title = trimmed(rest.substr(hashes + 1));
            // "# Title #"
            const size_t end = title.find_last_not_of('#');
            if (end != npos && end + 1 < title.size() && title[end] == ' ') {
                title = trimmed(title.substr(0, end));
            }
            finish(false);
            start(Part::Kind::HEADING);
            append(title);
            return;
        }
        if (const auto item = itemOf(rest)) {
            finish(false);
            start(Part::Kind::ITEM);
            parts.back().mark = item->mark;
            parts.back().level = std::min(static_cast<int>(indent / 2), MAX_LEVEL);
            append(item->text);
            return;
        }
        if (rest.front() == '|') {
            if (!collecting || parts.back().kind != Part::Kind::TABLE) {
                finish(false);
                start(Part::Kind::TABLE);
            }
            append(rest);
            return;
        }
        // A line further in goes on with the point above it
        const bool goesOn = collecting && (parts.back().kind == Part::Kind::TEXT ||
                                           (parts.back().kind == Part::Kind::ITEM && indent >= 2));
        if (!goesOn) {
            finish(false);
            start(Part::Kind::TEXT);
        }
        append(parts.back().kind == Part::Kind::ITEM ? rest : line);
    }

    void start(Part::Kind kind) {
        parts.push_back({kind, {}, {}, 0});
        collecting = true;
        lines = 0;
    }
    void append(std::string_view line) {
        if (lines++) {
            raw += '\n';
        }
        raw += line;
    }
    /// The part is complete. @param stillOpen whether more of it is to come
    void finish(bool stillOpen) {
        if (!collecting) {
            return;
        }
        collecting = false;
        Part& part = parts.back();
        if (!part.isMarkup()) {
            part.text = std::move(raw);
            // Nothing in it yet: an empty box would be a look of its own
            if (part.text.empty()) {
                parts.pop_back();
            }
        } else {
            std::string_view inside = raw;
            if (stillOpen) {
                // A mark of which not all may be there yet. An open one counts as closed anyway
                const size_t end = inside.find_last_not_of("*_`");
                inside = inside.substr(0, end == npos ? 0 : end + 1);
            }
            part.text = Inline(inside, stillOpen).markup();
        }
        raw.clear();
    }

    const std::string_view text;
    const bool open;
    std::vector<Part> parts;
    std::string raw;  ///< Of the part which is collected
    bool collecting = false;
    size_t lines = 0;
    size_t fence = 0;  ///< The length of the fence we are inside of, else 0
    char fenceMark = 0;
    size_t fenceIndent = 0;
};

}  // namespace

std::vector<Part> read(std::string_view text, bool open) {
    const std::string cleaned = clean(text);
    return Reader(cleaned, open).read();
}

Part plain(std::string_view text) {
    Part part;
    escape(part.text, clean(text));
    return part;
}

}  // namespace xoj::markdown
