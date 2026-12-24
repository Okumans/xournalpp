/*
 * Xournal++
 *
 * Tests for BytesDelta
 *
 * @license GNU GPLv2 or later
 */

#include <random>
#include <string>

#include <gtest/gtest.h>

#include "util/BytesDelta.h"

using xoj::util::BytesDelta;

namespace {
std::string noise(size_t size, unsigned seed) {
    std::mt19937 random(seed);
    std::string res(size, '\0');
    for (char& c: res) {
        c = static_cast<char>(random() & 0xffU);
    }
    return res;
}

void expectRoundTrip(const std::string& from, const std::string& to) {
    const auto res = BytesDelta::between(from, to).apply(from);
    ASSERT_TRUE(res.has_value());
    EXPECT_TRUE(*res == to);
}
}  // namespace

TEST(BytesDelta, GivesBackEveryKindOfInput) {
    const std::string a = noise(5000, 1);
    const std::string b = noise(3000, 2);
    for (const auto& [from, to]: {std::pair<std::string, std::string>{"", ""},
                                  {"", a},
                                  {a, ""},
                                  {a, a},
                                  {a, b},
                                  {"short", "shorter"},
                                  {std::string(10000, 'x'), std::string(12345, 'x')},
                                  {a, a.substr(1)},
                                  {a, "x" + a},
                                  {a + b, b + a},
                                  {a, a.substr(0, 128)},
                                  {a.substr(0, 128), a},
                                  {a, a.substr(0, 2000) + "inserted" + a.substr(2100)}}) {
        expectRoundTrip(from, to);
    }
}

TEST(BytesDelta, KeepsOnlyWhatDiffers) {
    const std::string first = noise(400000, 3);
    const std::string second = noise(300000, 4);
    // Large parts in another order, with other text between them: a PDF written anew
    const std::string from = "1 0 obj" + first + "2 0 obj" + second;
    const std::string to = "7 0 obj changed" + second + "endobj 8 0 obj" + first + "trailer";
    expectRoundTrip(from, to);
    EXPECT_LT(BytesDelta::between(from, to).getCost(), 1000U);
}

TEST(BytesDelta, RefusesOtherBytes) {
    const std::string from = noise(5000, 5);
    std::string other = from;
    other[2500] = static_cast<char>(other[2500] + 1);
    const auto delta = BytesDelta::between(from, noise(100, 6));
    EXPECT_TRUE(delta.apply(from));
    EXPECT_FALSE(delta.apply(other));
    EXPECT_FALSE(delta.apply(from.substr(1)));
}
