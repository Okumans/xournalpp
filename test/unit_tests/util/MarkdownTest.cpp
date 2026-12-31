/*
 * Xournal++
 *
 * The reader of Markdown: what it shows, and that nothing given to it can harm
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <pango/pango.h>

#include "util/Markdown.h"

using xoj::markdown::Part;
using xoj::markdown::read;
using Kind = Part::Kind;

namespace {

/// What is read on screen; fails if Pango does not take the markup
std::string shown(const Part& part) {
    if (!part.isMarkup()) {
        return part.text;
    }
    char* text = nullptr;
    GError* error = nullptr;
    if (!pango_parse_markup(part.text.c_str(), -1, 0, nullptr, &text, nullptr, &error)) {
        ADD_FAILURE() << "invalid markup: " << part.text << "\n" << error->message;
        g_error_free(error);
        return {};
    }
    std::string result = text;
    g_free(text);
    return result;
}

std::vector<std::string> lines(const std::vector<Part>& parts) {
    static const char* const NAMES[] = {"text", "heading", "item", "code", "table"};
    std::vector<std::string> result;
    for (const Part& p: parts) {
        std::string line = NAMES[static_cast<int>(p.kind)];
        if (p.kind == Kind::ITEM) {
            line += " " + std::to_string(p.level) + " " + p.mark;
        }
        result.push_back(line + ": " + p.text);
    }
    return result;
}

using Lines = std::vector<std::string>;

const std::string CODE_OPEN = "<span font_family=\"monospace\" size=\"90%\" background=\"#888888\" "
                              "background_alpha=\"20%\">";

}  // namespace

TEST(Markdown, blocks) {
    EXPECT_EQ(lines(read("# Title\nOne\ntwo\n\nThree\n- a\n* b\n  - c\n      - d\n3. e\n   more of e\n")),
              (Lines{"heading: Title", "text: One\ntwo", "text: Three", "item 0 \u2022: a", "item 0 \u2022: b",
                     "item 1 \u2022: c", "item 2 \u2022: d", "item 0 3.: e\nmore of e"}));
}

TEST(Markdown, codeBlocks) {
    EXPECT_EQ(lines(read("Look:\n```python\nif a < b:\n    **x**\n\n```\nafter")),
              (Lines{"text: Look:", "code: if a < b:\n    **x**\n", "text: after"}));
    EXPECT_EQ(lines(read("~~~~\n```\n~~~\n~~~~")), (Lines{"code: ```\n~~~"})) << "only its own fence closes it";
    EXPECT_EQ(lines(read("  ```\n  a\n    b\n  ```")), (Lines{"code: a\n  b"})) << "the indent of the fence goes";
    EXPECT_EQ(lines(read("```\nnot closed")), (Lines{"code: not closed"}));
}

TEST(Markdown, tablesKeepTheirLines) {
    EXPECT_EQ(lines(read("| a | b |\n|---|---|\n| 1 | 2 |\nx")),
              (Lines{"table: | a | b |\n|---|---|\n| 1 | 2 |", "text: x"}));
}

TEST(Markdown, inlineMarks) {
    EXPECT_EQ(lines(read("**bold** and *it* and __b__ and _i_")),
              (Lines{"text: <b>bold</b> and <i>it</i> and <b>b</b> and <i>i</i>"}));
    EXPECT_EQ(lines(read("***both*** **a *b* c**")), (Lines{"text: <b><i>both</i></b> <b>a <i>b</i> c</b>"}));
    EXPECT_EQ(lines(read("run `a **b** <c>` now")), (Lines{"text: run " + CODE_OPEN + "a **b** &lt;c&gt;</span> now"}));
    EXPECT_EQ(lines(read("`` a ` b ``")), (Lines{"text: " + CODE_OPEN + "a ` b</span>"}));
    EXPECT_EQ(lines(read("\\*not\\* <span size=\"x\">&amp;")),
              (Lines{"text: *not* &lt;span size=&quot;x&quot;&gt;&amp;amp;"}));
}

TEST(Markdown, whatIsNotAMarkStaysAsWritten) {
    for (const char* text: {"2 * 3 * 4", "a*b*c", "snake_case_name", "**not closed", "`not closed", "*.txt and *.md",
                            "a ** b", "__init__.py", "x_", "> quote", "<b>x</b>", "****", "![a](b.png)", "[a] (b)",
                            "[a]", "http://example.org/a_b_c"}) {
        const auto parts = read(text);
        ASSERT_EQ(parts.size(), 1u) << text;
        const std::string expected = std::string(text) == "__init__.py" ? "init.py" : text;
        EXPECT_EQ(shown(parts[0]), expected);
    }
    // Over two marks which are not closed, a closed pair still counts
    EXPECT_EQ(lines(read("*a **b** c")), (Lines{"text: *a <b>b</b> c"}));
}

TEST(Markdown, markedWordsInScriptsWithoutSpaces) {
    EXPECT_EQ(lines(read("นี่คือ**สำคัญ**มาก และ*นี่*")), (Lines{"text: นี่คือ<b>สำคัญ</b>มาก และ<i>นี่</i>"}));
}

TEST(Markdown, linksAreTextsWithTheAddressBehind) {
    EXPECT_EQ(lines(read("see [the **docs**](https://example.org/a_(b)?q=1&r=<) now")),
              (Lines{"text: see the <b>docs</b> (https://example.org/a_(b)?q=1&amp;r=&lt;) now"}));
    EXPECT_EQ(lines(read("[https://a.example](https://b.example)")),
              (Lines{"text: https://a.example (https://b.example)"}));
    EXPECT_EQ(lines(read("[x](x)")), (Lines{"text: x"}));
    for (const Part& p: read("<a href='x'>y</a> [z](javascript:alert(1))")) {
        EXPECT_EQ(p.text.find("<a"), std::string::npos);
    }
}

TEST(Markdown, controlCharactersAndBrokenBytes) {
    const std::string text("a\0b\x01\x07\r\nc\xff\xfe", 10);
    const auto parts = read(text);
    ASSERT_EQ(parts.size(), 1u);
    EXPECT_EQ(shown(parts[0]), "a\uFFFDb\nc\uFFFD\uFFFD");
}

TEST(Markdown, plainTexts) {
    EXPECT_EQ(shown(xoj::markdown::plain("**a** <b>\x01")), "**a** <b>");
    EXPECT_EQ(xoj::markdown::plain("a").kind, Kind::TEXT);
}

TEST(Markdown, whileItArrives) {
    EXPECT_EQ(lines(read("an **impor", true)), (Lines{"text: an <b>impor</b>"}));
    EXPECT_EQ(lines(read("an **important*", true)), (Lines{"text: an <b>important</b>"}));
    EXPECT_EQ(lines(read("an *", true)), (Lines{"text: an "}));
    EXPECT_EQ(lines(read("run `ls -", true)), (Lines{"text: run " + CODE_OPEN + "ls -</span>"}));
    EXPECT_EQ(lines(read("see [docs](https://exa", true)), (Lines{"text: see docs (https://exa"}));
    for (const char* start: {"#", "## ", "``", "```", "-", "- ", "1", "12.", "*", "**"}) {
        EXPECT_EQ(lines(read(std::string("a\n\n") + start, true)), (Lines{"text: a"})) << start;
    }
    EXPECT_EQ(lines(read("```\nx\n``", true)), (Lines{"code: x"})) << "half of the closing fence";
    EXPECT_EQ(lines(read("12", false)), (Lines{"text: 12"}));
    EXPECT_EQ(lines(read("| a", true)), (Lines{"table: | a"}));
}

/// Each part keeps its kind while the text grows, and no mark of a closed pair is ever seen
TEST(Markdown, aGrowingTextDoesNotFlicker) {
    const std::string answer = "## Light\n\nPlants make **sugar** from *light*, in the `thylakoid`.\n\n- first\n- "
                               "**second** point\n  - deeper\n\n1. one\n2. two\n\n```c\nint a = 2 * 3;\n```\n\n| a | b "
                               "|\n|---|---|\n\nSee [here](https://example.org/x) __now__.";
    std::vector<Part> before;
    for (size_t end = 1; end <= answer.size(); ++end) {
        const auto parts = read(std::string_view(answer).substr(0, end), true);
        for (size_t i = 0; i < std::min(parts.size(), before.size()); ++i) {
            EXPECT_EQ(parts[i].kind, before[i].kind) << answer.substr(0, end);
            if (i + 1 < before.size()) {
                EXPECT_EQ(parts[i], before[i]) << "an older part changes: " << answer.substr(0, end);
            }
        }
        EXPECT_GE(parts.size(), before.size()) << answer.substr(0, end);
        for (const Part& p: parts) {
            if (p.isMarkup()) {
                const std::string text = shown(p);
                EXPECT_EQ(text.find_first_of("*`#"), std::string::npos) << answer.substr(0, end) << "\n -> " << text;
            }
        }
        before = parts;
    }
    EXPECT_EQ(read(answer, false), before);
}

TEST(Markdown, randomAndHostileTexts) {
    static const char* const PIECES[] = {"a",   "B",   "1",      " ",    "  ",   "\n",   "\n\n",     "*",  "**",
                                         "***", "_",   "__",     "`",    "```",  "~~~",  "#",        "- ", "1. ",
                                         "|",   "[",   "]",      "(",    ")",    "](",   "!",        "\\", "<",
                                         ">",   "&",   "\"",     "'",    "<b>",  "&#1;", "\t",       "\r", "\x01",
                                         "é",   "ไทย", "\u202E", "\xff", "\xc3", "{",    "http://x", ".",  "</span>"};
    // XOPP_MARKDOWN_RUNS for a long run by hand
    const char* wanted = std::getenv("XOPP_MARKDOWN_RUNS");
    const int runs = wanted ? std::atoi(wanted) : 2000;
    for (int seed = 0; seed < runs; ++seed) {
        std::mt19937 random(static_cast<unsigned>(seed));
        std::string text;
        const int length = static_cast<int>(random() % 80);
        for (int i = 0; i < length; ++i) {
            if (random() % 12 == 0) {
                text += static_cast<char>(random() % 256);
            } else {
                text += PIECES[random() % std::size(PIECES)];
            }
        }
        for (const bool open: {false, true}) {
            const auto parts = read(text, open);
            ASSERT_LE(parts.size(), xoj::markdown::MAX_PARTS + 1);
            for (const Part& p: parts) {
                ASSERT_TRUE(g_utf8_validate(p.text.data(), static_cast<gssize>(p.text.size()), nullptr));
                ASSERT_LE(p.level, xoj::markdown::MAX_LEVEL);
                shown(p);
            }
            if (HasFailure()) {
                FAIL() << "seed " << seed;
            }
        }
    }
}

/// 200,000 letters of what makes a careless reader slow
TEST(Markdown, boundedTime) {
    for (const std::string piece: {"*a ", "**a", "[", "[a](", "[](((((", "` ``  ``` ", "_", "\n\n- a", "# \n", "<&>",
                                   "a*", "*_**__", "[a](b", "`a``b```c"}) {
        std::string text;
        while (text.size() < 200000) {
            text += piece;
        }
        for (const bool open: {false, true}) {
            const auto begin = std::chrono::steady_clock::now();
            const auto parts = read(text, open);
            const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - begin;
            // Generous: it guards against quadratic time, which takes seconds
            EXPECT_LT(took.count(), 1000) << piece;
            for (const Part& p: parts) {
                shown(p);
            }
        }
    }
}

TEST(Markdown, aFenceWithMoreThanOneWordBehindItIsText) {
    EXPECT_EQ(lines(read("~~~word~~~")), (Lines{"text: ~~~word~~~"}));
    EXPECT_EQ(lines(read("``` a sentence")), (Lines{"text: ``` a sentence"}));
    EXPECT_EQ(lines(read("~~~a~~~\nmore")), (Lines{"text: ~~~a~~~\nmore"}));
    EXPECT_EQ(lines(read("``` python\nx\n```")), (Lines{"code: x"}));
}

TEST(Markdown, aLoneReturnEndsALine) {
    EXPECT_EQ(lines(read("one\rtwo\r\nthree")), (Lines{"text: one\ntwo\nthree"}));
    EXPECT_EQ(xoj::markdown::plain("one\rtwo").text, "one\ntwo");
}

TEST(Markdown, anAddressCannotBeTurnedAround) {
    const auto parts = read("[bank.com](http://\u202Emoc.knab\u2066x\u2069)");
    ASSERT_EQ(parts.size(), 1U);
    EXPECT_EQ(shown(parts[0]), "bank.com (http://moc.knabx)");
}
