/*
 * Xournal++
 *
 * The small part of Markdown which is shown formatted: bold, italic, code, code blocks, lists, headings
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>      // for size_t
#include <string>       // for string
#include <string_view>  // for string_view
#include <vector>       // for vector

/**
 * Reads texts of strangers, such as the answer of an AI. Whatever is given, the result is valid Pango markup, and the
 * time grows with the length only. Nothing is loaded or run, and there are no links: the address stands behind the
 * words. What is not of the part which is read, or is not closed, is shown as it is written.
 */
namespace xoj::markdown {

struct Part {
    enum class Kind {
        TEXT,     ///< A paragraph
        HEADING,  ///< Of any level
        ITEM,     ///< One point of a list
        CODE,     ///< A code block
        TABLE,    ///< Lines of a table, as they are written
    };
    Kind kind = Kind::TEXT;
    /// Pango markup of TEXT, HEADING and ITEM. CODE and TABLE: the plain lines
    std::string text;
    std::string mark;  ///< Of an item: a bullet or its number
    int level = 0;     ///< Of an item: how deep it stands, 0 to MAX_LEVEL

    bool isMarkup() const { return kind != Kind::CODE && kind != Kind::TABLE; }
    bool operator==(const Part&) const = default;
};

inline constexpr int MAX_LEVEL = 2;
/// Beyond so many parts, the rest of the text is one plain paragraph
inline constexpr size_t MAX_PARTS = 300;
/// Bold and italic in each other; what is deeper is shown as written
inline constexpr size_t MAX_NESTING = 8;

/**
 * @param open more of the text is to come. Then what is begun at its end is shown as it will look when it is closed,
 * and a mark of which not all is there is not shown yet: a text which grows does not change between two looks
 */
std::vector<Part> read(std::string_view text, bool open = false);

/// A text which is not Markdown, as one paragraph
Part plain(std::string_view text);

}  // namespace xoj::markdown
