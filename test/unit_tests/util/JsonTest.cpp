/*
 * Xournal++
 *
 * util/Json: strict, safe with any input, the same on every system and in every locale
 *
 * @license GNU GPLv2 or later
 */

#include <clocale>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "util/Json.h"

using namespace xoj::json;

namespace {

/// What write() makes of what parse() reads, or "error"
std::string again(std::string_view text) {
    const auto value = parse(text);
    if (!value) {
        return "error";
    }
    return write(*value).value_or("cannot be written");
}

std::string nested(size_t depth, const char* open, const char* close) {
    std::string s;
    for (size_t i = 0; i < depth; ++i) {
        s += open;
    }
    s += "1";
    for (size_t i = 0; i < depth; ++i) {
        s += close;
    }
    return s;
}

}  // namespace

TEST(Json, readsAndWritesEveryKind) {
    EXPECT_EQ(again(" { \"a\" : [ 1 , -2.5 , true , false , null , \"x\" ] , \"b\" : { } } "),
              "{\"a\":[1,-2.5,true,false,null,\"x\"],\"b\":{}}");
    EXPECT_EQ(again("[]"), "[]");
    EXPECT_EQ(again("\"\""), "\"\"");
    EXPECT_EQ(again("-0"), "0");
}

TEST(Json, wholeNumbersStayWholeAndOthersStayNot) {
    const auto whole = parse("9223372036854775807");
    ASSERT_TRUE(whole);
    EXPECT_EQ(std::get<int64_t>(whole->data), std::numeric_limits<int64_t>::max());
    EXPECT_EQ(again("-9223372036854775808"), "-9223372036854775808");

    const auto three = parse("3.0");
    ASSERT_TRUE(three);
    EXPECT_TRUE(std::holds_alternative<double>(three->data));
    EXPECT_EQ(again("3.0"), "3.0");
    EXPECT_EQ(again("-0.0"), "-0.0");
    EXPECT_EQ(again("1e2"), "100.0");
    EXPECT_EQ(again("0.1"), "0.1");
    EXPECT_EQ(again("1e300"), "1e+300");
    EXPECT_EQ(again("1e-7"), "1e-7");
}

TEST(Json, hugeNumbers) {
    const auto big = parse("9223372036854775808");  // One more than fits
    ASSERT_TRUE(big);
    EXPECT_EQ(std::get<double>(big->data), 9223372036854775808.0);
    EXPECT_EQ(again("1e999"), "error");
    EXPECT_EQ(again("-1e999"), "error");
    EXPECT_EQ(again(std::string(2000, '9')), "error");
    EXPECT_EQ(again("1e-999"), "0.0");
}

TEST(Json, doublesComeBackExactly) {
    for (double d: {1.0 / 3.0, 3.141592653589793, 1e-320, std::numeric_limits<double>::max(),
                    std::numeric_limits<double>::denorm_min(), -123456789.125}) {
        const auto text = write(Value{d});
        ASSERT_TRUE(text);
        const auto back = parse(*text);
        ASSERT_TRUE(back) << *text;
        EXPECT_EQ(std::get<double>(back->data), d) << *text;
    }
    EXPECT_FALSE(write(Value{std::nan("")}));
    EXPECT_FALSE(write(Value{std::numeric_limits<double>::infinity()}));
}

TEST(Json, theLocaleChangesNothing) {
    const char* before = std::setlocale(LC_NUMERIC, nullptr);
    const std::string old = before ? before : "C";
    // A locale with a decimal comma, if the system has one
    for (const char* locale: {"de_DE.UTF-8", "fr_FR.UTF-8", "th_TH.UTF-8"}) {
        if (std::setlocale(LC_NUMERIC, locale)) {
            break;
        }
    }
    EXPECT_EQ(again("[1.5,2.25e-3]"), "[1.5,0.00225]");
    std::setlocale(LC_NUMERIC, old.c_str());
}

TEST(Json, stringsAndEscapes) {
    const auto text = parse(R"("a\"\\\/\b\f\n\r\tb é \u00e9 \ud83d\ude00 \u0000")");
    ASSERT_TRUE(text);
    const std::string expected = std::string("a\"\\/\b\f\n\r\tb \xc3\xa9 \xc3\xa9 \xf0\x9f\x98\x80 ") + '\0';
    EXPECT_EQ(std::get<std::string>(text->data), expected);
    EXPECT_EQ(write(*text), "\"a\\\"\\\\/\\u0008\\u000c\\u000a\\u000d\\u0009b \xc3\xa9 \xc3\xa9 \xf0\x9f\x98\x80 "
                            "\\u0000\"");
}

TEST(Json, whatXmlDoesNotAllowIsEscaped) {
    const Value value{std::string("\x01 \x7f \xef\xbf\xbe \xef\xbf\xbf \xef\xbf\xbd")};
    EXPECT_EQ(write(value), "\"\\u0001 \x7f \\ufffe \\uffff \xef\xbf\xbd\"");
    EXPECT_EQ(std::get<std::string>(parse(*write(value))->data), std::get<std::string>(value.data));
}

TEST(Json, surrogatesWithoutPartnerAreRefused) {
    for (const char* text:
         {R"("\ud800")", R"("\udc00")", R"("\ud800x")", R"("\ud800\n")", R"("\ud800\u0041")", R"("\ud800\ud800")"}) {
        EXPECT_EQ(again(text), "error") << text;
    }
}

TEST(Json, brokenUtf8IsRefused) {
    for (const std::string text: {"\"\xff\"", "\"\xc3\"", "\"\xc0\xaf\"", "\"\xed\xa0\x80\"", "\"\xf4\x90\x80\x80\""}) {
        EXPECT_EQ(again(text), "error");
    }
    EXPECT_FALSE(write(Value{std::string("\xff")}));
    EXPECT_FALSE(write(Value{Object{{"\xff", Value{true}}}}));
    EXPECT_EQ(again(std::string("\"a\0b\"", 5)), "error") << "a raw NUL is a control character";
}

TEST(Json, doubledNamesAreRefused) {
    EXPECT_EQ(again(R"({"a":1,"a":1})"), "error");
    EXPECT_EQ(again(R"({"a":1,"b":{"c":1},"\u0061":2})"), "error");
    EXPECT_EQ(again(R"({"a":{"a":1}})"), R"({"a":{"a":1}})");
    EXPECT_FALSE(write(Value{Object{{"a", Value{true}}, {"a", Value{false}}}}));
}

TEST(Json, notTheStandard) {
    for (const char* text: {"",
                            " ",
                            "{",
                            "}",
                            "[",
                            "]",
                            "[1,]",
                            "{\"a\":1,}",
                            "[1 2]",
                            "{a:1}",
                            "'a'",
                            "01",
                            "1.",
                            ".5",
                            "+1",
                            "- 1",
                            "1e",
                            "1e+",
                            "NaN",
                            "Infinity",
                            "tru",
                            "truex",
                            "nul",
                            "1 1",
                            "[1]x",
                            "/**/1",
                            "0x10",
                            "\"a",
                            "\"\\x\"",
                            "\"\t\"",
                            "\"\n\"",
                            "\"\\u12\"",
                            "{\"a\"}",
                            "{\"a\":}",
                            "{1:2}",
                            "\xef\xbb\xbf"
                            "1"}) {
        std::string error;
        EXPECT_FALSE(parse(text, &error)) << text;
        EXPECT_FALSE(error.empty()) << text;
    }
    EXPECT_FALSE(parse(std::string_view()));
}

TEST(Json, cutOffInput) {
    const std::string whole = R"({"a":[1.5e+3,true,null,"x\ud83d\ude00é"],"b":{"c":-12}})";
    ASSERT_TRUE(parse(whole));
    for (size_t length = 0; length < whole.size(); ++length) {
        // Its own memory, so that reading beyond the end is seen by AddressSanitizer
        const std::vector<char> part(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length));
        EXPECT_FALSE(parse(std::string_view(part.data(), part.size()))) << length;
    }
}

TEST(Json, theNumberOfValuesCanBeLimited) {
    std::string error;
    size_t parsed = 0;
    EXPECT_TRUE(parse("[1,{\"a\":2}]", &error, {.values = 4}, &parsed));
    EXPECT_EQ(parsed, 4U);
    EXPECT_FALSE(parse("[1,{\"a\":2}]", &error, {.values = 3}, &parsed));
    EXPECT_EQ(error, "there are too many values at byte 9");
    EXPECT_EQ(parsed, 3U);

    // 2 MB of "0," stops right at the 40,000 value limit
    std::string flood = "[";
    flood.reserve((2U << 20) + 16);
    while (flood.size() + 2 < (2U << 20)) {
        flood += "0,";
    }
    flood += "0]";
    EXPECT_FALSE(parse(flood, &error, {.values = 40'000}, &parsed));
    EXPECT_EQ(parsed, 40'000U);
    EXPECT_NE(error.find("too many values"), std::string::npos);
}

TEST(Json, aCallerMayAllowMoreLevels) {
    const auto deep = parse(nested(100, "[", "]"), nullptr, {.depth = 128});
    ASSERT_TRUE(deep);
    EXPECT_FALSE(write(*deep)) << "what is kept stays readable for older versions";
    EXPECT_EQ(write(*deep, 128), nested(100, "[", "]"));
    EXPECT_FALSE(parse(nested(129, "[", "]"), nullptr, {.depth = 128}));
}

TEST(Json, halfASurrogatePairCanBeReplaced) {
    const auto read = [](std::string_view text) {
        const auto value = parse(text, nullptr, {.halfPairs = HalfPairs::REPLACE});
        return value ? std::get<std::string>(value->data) : std::string("(refused)");
    };
    const std::string mark = "\xef\xbf\xbd";
    EXPECT_EQ(read("\"a\\ud83d\""), "a" + mark);
    EXPECT_EQ(read("\"\\ude00 morning\""), mark + " morning");
    EXPECT_EQ(read("\"\\ud83dx\\ud83d\\n\""), mark + "x" + mark + "\n");
    EXPECT_EQ(read("\"\\ud83d\\ud83d\\ude00\""), mark + "\xf0\x9f\x98\x80");
    EXPECT_EQ(read("\"\\ud83d\\uzz\""), "(refused)");
    EXPECT_FALSE(parse("\"\\udc00\"")) << "what documents keep stays strict";
}

TEST(Json, textWhichIsNoUtf8SaysWhere) {
    std::string error;
    EXPECT_FALSE(parse("[\"a\xff\"]", &error));
    EXPECT_EQ(error, "the text is not valid UTF-8 at byte 4");
}

TEST(Json, depthIsLimited) {
    EXPECT_TRUE(parse(nested(MAX_DEPTH, "[", "]")));
    EXPECT_FALSE(parse(nested(MAX_DEPTH + 1, "[", "]")));
    EXPECT_TRUE(parse(nested(MAX_DEPTH, "{\"a\":", "}")));
    EXPECT_FALSE(parse(nested(MAX_DEPTH + 1, "{\"a\":", "}")));
    EXPECT_FALSE(parse(std::string(10'000'000, '['))) << "no stack overflow";
    EXPECT_FALSE(parse(std::string(10'000'000, '{')));

    auto value = parse(nested(MAX_DEPTH, "[", "]"));
    ASSERT_TRUE(value);
    EXPECT_TRUE(write(*value));
    const Value deeper{Array{std::move(*value)}};
    EXPECT_FALSE(write(deeper));
}

TEST(Json, manyNamesAreNotSlow) {
    std::string text = "{";
    for (int i = 0; i < 100'000; ++i) {
        text += "\"" + std::to_string(i) + "\":0,";
    }
    text += "\"0\":0}";
    EXPECT_FALSE(parse(text));
}

/// Whatever parse() accepts must be written, read again, and written the same
TEST(Json, randomInput) {
    static constexpr const char* PIECES[] = {"{",   "}",    "[",     "]",     ",",       ":",    "\"",   "\\",
                                             "\\u", "d800", "dc00",  "true",  "null",    "1",    "-",    ".",
                                             "e",   "+",    "0",     " ",     "\n",      "\xc3", "\xa9", "\xff",
                                             "a",   "\x01", "false", "99999", "{\"a\":", "[1,2]"};
    std::mt19937 random(20261226);
    for (int round = 0; round < 100'000; ++round) {
        std::string text;
        for (auto n = random() % 24; n > 0; --n) {
            if (random() % 20 == 0) {
                text += static_cast<char>(random() % 256);
            } else {
                text += PIECES[random() % std::size(PIECES)];
            }
        }
        const std::vector<char> exact(text.begin(), text.end());
        if (const auto value = parse(std::string_view(exact.data(), exact.size()))) {
            const auto written = write(*value);
            ASSERT_TRUE(written) << text;
            ASSERT_EQ(again(*written), *written) << text;
        }
    }
}
