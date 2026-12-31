/*
 * Xournal++
 *
 * Where the output of a program is cut: whatever way it arrives, the parts are the same
 *
 * @license GNU GPLv2 or later
 */

#include <random>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>

#include "plugin/process/OutputSink.h"

namespace {

struct Parts {
    std::vector<std::string> texts;
    std::vector<bool> cut;
};

/// Feeds the text in chunks of random sizes and hands on as the parts come
template <class Cutter>
Parts feed(const std::string& text, std::mt19937& random, size_t largest) {
    CutOutput sink(std::make_unique<Cutter>(), []() {});
    Parts parts;
    const auto handOn = [&]() {
        while (auto piece = sink.next()) {
            parts.texts.push_back(std::move(piece->text));
            parts.cut.push_back(piece->cut);
        }
    };
    for (size_t at = 0; at < text.size();) {
        const size_t size = std::min(text.size() - at, std::uniform_int_distribution<size_t>(1, largest)(random));
        sink.take(std::string_view(text).substr(at, size));
        at += size;
        if (random() % 3 != 0) {
            handOn();
        }
    }
    sink.end();
    handOn();
    return parts;
}

std::string randomText(std::mt19937& random, size_t characters) {
    const std::vector<std::string> alphabet = {"a", "b", " ", "\n", "\r", "\r\n", "ä", "ก", "😀"};
    std::string text;
    for (size_t i = 0; i < characters; ++i) {
        text += alphabet[random() % alphabet.size()];
    }
    return text;
}

/// What the cutter has to give, in the plainest way
std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> lines;
    std::string line;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' || text[i] == '\r') {
            lines.push_back(std::move(line));
            line.clear();
            if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
        } else {
            line += text[i];
        }
    }
    if (!line.empty()) {
        lines.push_back(std::move(line));
    }
    return lines;
}

}  // namespace

TEST(OutputSinkTest, theLinesAreTheSameWhereverTheTextIsCutIntoChunks) {
    std::mt19937 random(1);
    for (int round = 0; round < 500; ++round) {
        const std::string text = randomText(random, random() % 60);
        EXPECT_EQ(feed<LineCutter>(text, random, 7).texts, linesOf(text)) << g_strescape(text.c_str(), nullptr);
    }
}

TEST(OutputSinkTest, thePiecesAreTheTextAndCutNoCharacter) {
    std::mt19937 random(2);
    for (int round = 0; round < 500; ++round) {
        const std::string text = randomText(random, random() % 60);
        std::string together;
        for (const std::string& piece: feed<TextCutter>(text, random, 5).texts) {
            EXPECT_FALSE(piece.empty());
            EXPECT_TRUE(g_utf8_validate(piece.data(), static_cast<gssize>(piece.size()), nullptr));
            together += piece;
        }
        EXPECT_EQ(together, text);
    }
}

TEST(OutputSinkTest, bytesWhichAreNoUtf8AndAnUnfinishedCharacterStay) {
    std::mt19937 random(3);
    const std::string text = std::string("a\xff\x80\x80\x80\x80 b\0c\xe0\xb8", 12);
    std::string together;
    for (const std::string& piece: feed<TextCutter>(text, random, 1).texts) {
        together += piece;
    }
    EXPECT_EQ(together, text);
}

TEST(OutputSinkTest, aPieceHasAtMost64KiB) {
    std::mt19937 random(4);
    const std::string text = "x" + std::string(200000, '\xc3') + std::string(100000, 'y');
    std::string together;
    for (const std::string& piece: feed<TextCutter>(text, random, 1000000).texts) {
        EXPECT_LE(piece.size(), TextCutter::MAX_PIECE);
        together += piece;
    }
    EXPECT_EQ(together, text);
}

TEST(OutputSinkTest, aLineOfMoreThan4MiBIsCutAndItsRestThrownAway) {
    std::mt19937 random(5);
    constexpr size_t MAX = LineCutter::MAX_LINE;
    for (const size_t length: {MAX - 1, MAX, MAX + 1, MAX + 200000}) {
        for (const char* end: {"\n", "\r\n", "\r", ""}) {
            const std::string text = std::string(length, 'l') + end + (*end ? "next\n" : "");
            const Parts parts = feed<LineCutter>(text, random, 100000);
            const bool tooLong = length > MAX;
            ASSERT_EQ(parts.texts.size(), *end ? 2U : 1U) << length;
            EXPECT_EQ(parts.texts[0].size(), std::min(length, MAX));
            EXPECT_EQ(parts.cut[0], tooLong) << length;
            if (*end) {
                EXPECT_EQ(parts.texts[1], "next");
                EXPECT_FALSE(parts.cut[1]);
            }
        }
    }
}

TEST(OutputSinkTest, noMoreIsWantedOnce128KiBWaitForTheScript) {
    int arrived = 0;
    CutOutput sink(std::make_unique<LineCutter>(), [&]() { ++arrived; });
    const std::string lines(64 * 1024, '\n');
    sink.take(lines);
    EXPECT_TRUE(sink.wantsMore());
    sink.take(lines);
    EXPECT_FALSE(sink.wantsMore());
    for (size_t i = 0; i < lines.size() + 1; ++i) {
        ASSERT_TRUE(sink.next());
    }
    EXPECT_TRUE(sink.wantsMore());
    EXPECT_EQ(arrived, 2);
}

TEST(OutputSinkTest, aLongLineIsReadOnUntilItHasItsEnd) {
    CutOutput sink(std::make_unique<LineCutter>(), []() {});
    sink.take(std::string(CutOutput::ENOUGH * 2, 'l'));
    EXPECT_TRUE(sink.wantsMore()) << "else the program would wait for the script for ever";
    sink.take("\n");
    EXPECT_FALSE(sink.wantsMore());
}

TEST(OutputSinkTest, whatIsDiscardedIsGone) {
    CutOutput sink(std::make_unique<LineCutter>(), []() {});
    sink.take("one\ntwo\n");
    EXPECT_TRUE(sink.hasPiece());
    sink.discard();
    sink.take("three\n");
    sink.end();
    EXPECT_FALSE(sink.hasPiece());
    EXPECT_TRUE(sink.wantsMore());
}

TEST(OutputSinkTest, aLineWhichIsCutEndsNoCharacterInTheMiddle) {
    std::mt19937 random(6);
    // The character of 3 bytes begins one byte before the limit
    const std::string text = std::string(LineCutter::MAX_LINE - 1, 'l') + "ก and more\nnext\n";
    const Parts parts = feed<LineCutter>(text, random, 100000);
    ASSERT_EQ(parts.texts.size(), 2U);
    EXPECT_EQ(parts.texts[0].size(), LineCutter::MAX_LINE - 1);
    EXPECT_TRUE(parts.cut[0]);
    EXPECT_EQ(parts.texts[1], "next");
}
