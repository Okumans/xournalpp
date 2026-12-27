#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "model/LinkTarget.h"
#include "model/Text.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

namespace {

auto serializeText(const Text& text) -> std::string {
    ObjectOutputStream output(new BinObjectEncoding);
    text.serialize(output);

    GString* data = output.stealData();
    std::string result(data->str, data->len);
    g_string_free(data, true);
    return result;
}

auto deserializeText(const std::string& data) -> std::unique_ptr<Text> {
    ObjectInputStream input;
    EXPECT_TRUE(input.read(data.c_str(), data.size() + 1));

    auto text = std::make_unique<Text>();
    text->readSerialized(input);
    return text;
}

void expectSameStyles(const Text& lhs, const Text& rhs) {
    ASSERT_EQ(lhs.getStyleRuns().size(), rhs.getStyleRuns().size());
    for (size_t i = 0; i < lhs.getStyleRuns().size(); i++) {
        const auto& left = lhs.getStyleRuns()[i];
        const auto& right = rhs.getStyleRuns()[i];
        EXPECT_EQ(left.start, right.start);
        EXPECT_EQ(left.end, right.end);
        EXPECT_EQ(left.attributes, right.attributes);
        EXPECT_EQ(left.font.getName(), right.font.getName());
        EXPECT_DOUBLE_EQ(left.font.getSize(), right.font.getSize());
        ASSERT_EQ(left.color.has_value(), right.color.has_value());
        if (left.color) {
            EXPECT_EQ(*left.color, *right.color);
        }
    }
}

}  // namespace

TEST(Text, inlineStyleRangesUseUtf8ByteBoundaries) {
    Text text;
    text.setText("ab 世界cd");

    // The first CJK character starts at byte 3; each CJK character uses three bytes.
    text.setBold(3, 9, true);
    text.setItalic(6, text.getText().size(), true);
    text.setFontSize(6, 9, 20);

    const auto& runs = text.getStyleRuns();
    ASSERT_EQ(runs.size(), 3);

    EXPECT_EQ(runs[0].start, 3U);
    EXPECT_EQ(runs[0].end, 6U);
    EXPECT_TRUE(Text::isBold(runs[0].font));
    EXPECT_FALSE(Text::isItalic(runs[0].font));
    EXPECT_DOUBLE_EQ(runs[0].font.getSize(), 12);

    EXPECT_EQ(runs[1].start, 6U);
    EXPECT_EQ(runs[1].end, 9U);
    EXPECT_TRUE(Text::isBold(runs[1].font));
    EXPECT_TRUE(Text::isItalic(runs[1].font));
    EXPECT_DOUBLE_EQ(runs[1].font.getSize(), 20);

    EXPECT_EQ(runs[2].start, 9U);
    EXPECT_EQ(runs[2].end, text.getText().size());
    EXPECT_FALSE(Text::isBold(runs[2].font));
    EXPECT_TRUE(Text::isItalic(runs[2].font));

    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(3)));
    EXPECT_TRUE(Text::isItalic(text.getFontAtByteOffset(6)));
    EXPECT_FALSE(Text::isBold(text.getFontAtByteOffset(9)));

    text.setFontRange(4, 8, text.getFont());
    EXPECT_EQ(text.getStyleRuns().size(), 3U);

    text.setFontRange(3, 6, text.getFont());
    EXPECT_EQ(text.getStyleRuns().size(), 2U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 6U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 9U);
    EXPECT_EQ(text.getStyleRuns()[1].start, 9U);
    EXPECT_EQ(text.getStyleRuns()[1].end, text.getText().size());
}

TEST(Text, inlineStylesRoundTripThroughTextSerialization) {
    Text original;
    original.setText("styled text");
    original.setColorRange(0, 6, Color{0xffff0000U});
    original.setBold(0, 6, true);
    original.setItalic(3, 11, true);
    original.setFontSize(3, 6, 18.5);

    const auto serializedStyles = original.serializeStyleRuns();
    ASSERT_FALSE(serializedStyles.empty());

    Text xmlRoundTrip;
    xmlRoundTrip.setText(original.getText());
    ASSERT_TRUE(xmlRoundTrip.deserializeStyleRuns(serializedStyles));
    expectSameStyles(original, xmlRoundTrip);

    auto binaryRoundTrip = deserializeText(serializeText(original));
    ASSERT_EQ(binaryRoundTrip->getText(), original.getText());
    expectSameStyles(original, *binaryRoundTrip);
}

TEST(Text, inlineColorsUseUtf8ByteBoundaries) {
    Text text;
    text.setText("ab 世界cd");
    const Color red{0xffff0000U};
    const Color blue{0xff0000ffU};

    // The first CJK character starts at byte 3; each CJK character uses three bytes.
    text.setColorRange(3, 9, red);
    text.setColorRange(6, text.getText().size(), blue);

    ASSERT_EQ(text.getStyleRuns().size(), 2U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 3U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 6U);
    ASSERT_TRUE(text.getStyleRuns()[0].color.has_value());
    EXPECT_EQ(*text.getStyleRuns()[0].color, red);
    EXPECT_EQ(text.getStyleRuns()[1].start, 6U);
    EXPECT_EQ(text.getStyleRuns()[1].end, text.getText().size());
    ASSERT_TRUE(text.getStyleRuns()[1].color.has_value());
    EXPECT_EQ(*text.getStyleRuns()[1].color, blue);

    EXPECT_EQ(text.getColorAtByteOffset(0), text.getColor());
    EXPECT_EQ(text.getColorAtByteOffset(3), red);
    EXPECT_EQ(text.getColorAtByteOffset(6), blue);

    // Restoring the base color removes the inline override for that range.
    text.setColorRange(3, 6, text.getColor());
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 6U);
    EXPECT_EQ(text.getStyleRuns()[0].end, text.getText().size());
    EXPECT_EQ(text.getColorAtByteOffset(3), text.getColor());
}

TEST(Text, legacyFontOnlyStylesInheritObjectColor) {
    Text text;
    text.setText("abc");
    const Color green{0xff00ff00U};
    text.setColor(green);

    ASSERT_TRUE(text.deserializeStyleRuns("0-3:U2Fucw==:16"));
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_FALSE(text.getStyleRuns()[0].color.has_value());
    EXPECT_EQ(text.getColorAtByteOffset(1), green);
}

TEST(Text, textWithoutStylesKeepsLegacyBinaryLayoutReadable) {
    Text original;
    original.setText("plain text");

    auto roundTrip = deserializeText(serializeText(original));
    ASSERT_EQ(roundTrip->getText(), original.getText());
    EXPECT_TRUE(roundTrip->getStyleRuns().empty());
}

TEST(Text, scalingTransformsInlineStyledText) {
    Text text;
    text.setText("scaled");
    text.setBold(0, 3, true);
    text.setFontSize(3, 6, 20);

    text.scale(0, 0, 2, 2, 0, false);

    ASSERT_EQ(text.getStyleRuns().size(), 2U);
    EXPECT_DOUBLE_EQ(text.getStyleRuns()[0].font.getSize(), 12);
    EXPECT_DOUBLE_EQ(text.getStyleRuns()[1].font.getSize(), 20);
    EXPECT_DOUBLE_EQ(text.getTransformation().xx, 2);
    EXPECT_DOUBLE_EQ(text.getTransformation().yy, 2);
}

TEST(Text, finalCharacterCanBeResized) {
    Text text;
    text.setText("hello cat");

    text.setFontSize(text.getText().size() - 1, text.getText().size(), 20);
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].start, text.getText().size() - 1);
    EXPECT_EQ(text.getStyleRuns()[0].end, text.getText().size());
    EXPECT_DOUBLE_EQ(text.getStyleRuns()[0].font.getSize(), 20);

    text.adjustFontSize(text.getText().size() - 1, text.getText().size(), -1);
    EXPECT_DOUBLE_EQ(text.getStyleRuns()[0].font.getSize(), 19);
}

TEST(Text, finalCharacterCanBeResizedAfterAnEarlierPartialRange) {
    Text text;
    text.setText("hello cat");

    // Reproduce a word whose preceding characters already have an inline
    // style, then format the complete word through the buffer end.
    text.setFontSize(6, 8, 20);
    text.setFontSize(6, text.getText().size(), 21);

    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 6U);
    EXPECT_EQ(text.getStyleRuns()[0].end, text.getText().size());
    EXPECT_DOUBLE_EQ(text.getStyleRuns()[0].font.getSize(), 21);
}

TEST(Text, invalidInlineStylesAreIgnored) {
    Text text;
    text.setText("abc");

    EXPECT_TRUE(text.deserializeStyleRuns(""));
    EXPECT_TRUE(text.getStyleRuns().empty());

    // The first record has an empty font name; the valid record should survive.
    EXPECT_FALSE(text.deserializeStyleRuns("1-2::12;0-1:U2Fucw==:13"));
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].start, 0U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 1U);
}

TEST(Text, decorationsPreserveOverlappingFontsColorsAndUtf8Ranges) {
    Text text;
    text.setText("ab 世界cd");
    text.setBold(3, 9, true);
    text.setColorRange(6, 9, Color{0xffff0000U});
    text.setAttribute(3, 9, Text::UNDERLINE, true);
    text.setAttribute(6, text.getText().size(), Text::STRIKETHROUGH, true);
    text.setAttribute(6, 9, Text::SUPERSCRIPT, true);
    text.setFontSize(6, 9, 20);

    EXPECT_EQ(text.getAttributesAtByteOffset(0), 0U);
    EXPECT_EQ(text.getAttributesAtByteOffset(3), Text::UNDERLINE);
    EXPECT_EQ(text.getAttributesAtByteOffset(6), Text::UNDERLINE | Text::STRIKETHROUGH | Text::SUPERSCRIPT);
    EXPECT_EQ(text.getAttributesAtByteOffset(9), Text::STRIKETHROUGH);
    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(6)));
    EXPECT_DOUBLE_EQ(text.getFontAtByteOffset(6).getSize(), 20);
    EXPECT_EQ(text.getColorAtByteOffset(6), Color{0xffff0000U});

    // Invalid UTF-8 boundaries cannot partially decorate a character.
    text.setAttribute(4, 8, Text::SUBSCRIPT, true);
    EXPECT_EQ(text.getAttributesAtByteOffset(6), Text::UNDERLINE | Text::STRIKETHROUGH | Text::SUPERSCRIPT);

    text.setAttribute(6, 9, Text::SUPERSCRIPT, false);
    text.setAttribute(3, 9, Text::UNDERLINE, false);
    EXPECT_EQ(text.getAttributesAtByteOffset(3), 0U);
    EXPECT_EQ(text.getAttributesAtByteOffset(6), Text::STRIKETHROUGH);
    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(6)));
    EXPECT_EQ(text.getColorAtByteOffset(6), Color{0xffff0000U});
}

TEST(Text, scriptModesReplaceEachOtherAndCanReturnToBaseline) {
    Text text;
    text.setText("H2O x2");
    text.setAttribute(1, 2, Text::UNDERLINE, true);
    text.setAttribute(1, 2, Text::SUBSCRIPT, true);
    EXPECT_EQ(text.getAttributesAtByteOffset(1), Text::UNDERLINE | Text::SUBSCRIPT);

    text.setAttribute(1, 2, Text::SUPERSCRIPT, true);
    EXPECT_EQ(text.getAttributesAtByteOffset(1), Text::UNDERLINE | Text::SUPERSCRIPT);
    text.setAttribute(1, 2, Text::SUPERSCRIPT, false);
    EXPECT_EQ(text.getAttributesAtByteOffset(1), Text::UNDERLINE);
    text.setAttribute(1, 2, Text::UNDERLINE, false);
    EXPECT_TRUE(text.getStyleRuns().empty());
}

TEST(Text, decorationsRoundTripThroughXmlStylesBinaryAndClone) {
    Text original;
    original.setText("a世界z");
    original.setAttribute(0, 4, Text::UNDERLINE, true);
    original.setAttribute(1, 7, Text::STRIKETHROUGH, true);
    original.setAttribute(1, 4, Text::SUPERSCRIPT, true);
    original.setAttribute(4, 7, Text::SUBSCRIPT, true);
    original.setItalic(1, 7, true);
    original.setColorRange(4, 7, Color{0xff123456U});

    Text restored;
    restored.setText(original.getText());
    ASSERT_TRUE(restored.deserializeStyleRuns(original.serializeStyleRuns()));
    expectSameStyles(original, restored);
    expectSameStyles(original, *deserializeText(serializeText(original)));
    expectSameStyles(original, *original.cloneText());

    Text invalid;
    invalid.setText("abc");
    EXPECT_FALSE(invalid.deserializeStyleRuns("0-3:U2Fucw==:12:-:12"));  // Both script modes
    EXPECT_TRUE(invalid.getStyleRuns().empty());
    EXPECT_FALSE(invalid.deserializeStyleRuns("0-3:U2Fucw==:12:-:16"));  // Unknown flag
    EXPECT_FALSE(invalid.deserializeStyleRuns("0-3:U2Fucw==:12:-:-1"));
    EXPECT_FALSE(invalid.deserializeStyleRuns("0-3:U2Fucw==:12:-:1:2"));
}

TEST(Text, decorationRunsMergeAndSurviveFontAndColorChanges) {
    Text text;
    text.setText("abcd");
    text.setAttribute(0, 2, Text::UNDERLINE, true);
    text.setAttribute(2, 4, Text::UNDERLINE, true);
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 4U);

    text.setFont(XojFont("Serif", 24));
    text.setFontRange(0, 4, text.getFont());
    text.setColor(Color{0xff123456U});
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].attributes, Text::UNDERLINE);
    text.setAttribute(0, 4, Text::UNDERLINE, false);
    EXPECT_TRUE(text.getStyleRuns().empty());
}

TEST(Text, decorationsProducePangoAttributesForRenderingAndExport) {
    Text text;
    text.setText("ab");
    text.setAttribute(0, 2, Text::UNDERLINE, true);
    text.setAttribute(0, 2, Text::STRIKETHROUGH, true);
    text.setAttribute(0, 1, Text::SUPERSCRIPT, true);
    text.setAttribute(1, 2, Text::SUBSCRIPT, true);
    text.setFontSize(1, 2, 24);

    auto attributes = text.createPangoAttrList();
    auto* iter = pango_attr_list_get_iterator(attributes.get());
    auto* underline = pango_attr_iterator_get(iter, PANGO_ATTR_UNDERLINE);
    auto* strike = pango_attr_iterator_get(iter, PANGO_ATTR_STRIKETHROUGH);
    auto* scale = pango_attr_iterator_get(iter, PANGO_ATTR_SCALE);
    auto* rise = pango_attr_iterator_get(iter, PANGO_ATTR_RISE);
    ASSERT_NE(underline, nullptr);
    ASSERT_NE(strike, nullptr);
    ASSERT_NE(scale, nullptr);
    ASSERT_NE(rise, nullptr);
    EXPECT_EQ(reinterpret_cast<PangoAttrInt*>(underline)->value, PANGO_UNDERLINE_SINGLE);
    EXPECT_EQ(reinterpret_cast<PangoAttrInt*>(strike)->value, 1);
    EXPECT_DOUBLE_EQ(reinterpret_cast<PangoAttrFloat*>(scale)->value, 0.75);
    EXPECT_EQ(reinterpret_cast<PangoAttrInt*>(rise)->value, static_cast<int>(12 * 0.4 * PANGO_SCALE));

    ASSERT_TRUE(pango_attr_iterator_next(iter));
    rise = pango_attr_iterator_get(iter, PANGO_ATTR_RISE);
    ASSERT_NE(rise, nullptr);
    EXPECT_EQ(reinterpret_cast<PangoAttrInt*>(rise)->value, static_cast<int>(-24 * 0.2 * PANGO_SCALE));
    pango_attr_iterator_destroy(iter);
}

namespace {
constexpr Color YELLOW{0x80ffe066U};
constexpr Color GREEN{0x808ce99aU};
}  // namespace

TEST(Text, highlightFollowsTheRulesOfTheOtherStyles) {
    Text text;
    text.setText("abcdefgh");
    EXPECT_FALSE(text.getHighlightAtByteOffset(0));

    // Touching ranges of one color are one run, another color cuts into it
    text.setHighlightRange(0, 3, YELLOW);
    text.setHighlightRange(3, 8, YELLOW);
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    EXPECT_EQ(text.getStyleRuns()[0].end, 8U);
    text.setHighlightRange(2, 4, GREEN);
    ASSERT_EQ(text.getStyleRuns().size(), 3U);
    EXPECT_EQ(text.getHighlightAtByteOffset(1), YELLOW);
    EXPECT_EQ(text.getHighlightAtByteOffset(2), GREEN);
    EXPECT_EQ(text.getHighlightAtByteOffset(4), YELLOW);
    EXPECT_EQ(text.getHighlightAtByteOffset(8), YELLOW);  // At the end: of the last character, like the color

    // It is independent of the other styles and survives a change of the base style
    text.setBold(0, 4, true);
    text.setColorRange(1, 2, Color{0xffff0000U});
    text.setColor(Color{0xff123456U});
    text.setFont(XojFont("Serif", 20));
    EXPECT_EQ(text.getHighlightAtByteOffset(1), YELLOW);
    EXPECT_EQ(text.getHighlightAtByteOffset(3), GREEN);
    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(3)));

    // Removing it leaves the rest
    text.setHighlightRange(0, 8, std::nullopt);
    for (size_t i = 0; i < 8; ++i) {
        EXPECT_FALSE(text.getHighlightAtByteOffset(i)) << i;
    }
    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(3)));
    EXPECT_EQ(text.getColorAtByteOffset(1), Color{0xffff0000U});
}

TEST(Text, aFullyTransparentHighlightIsNone) {
    Text text;
    text.setText("ab");
    text.setHighlightRange(0, 2, YELLOW);
    text.setHighlightRange(0, 2, Color{0x00ffe066U});
    EXPECT_TRUE(text.getStyleRuns().empty());
}

TEST(Text, highlightSurvivesCloneStreamAndStyles) {
    Text original;
    original.setText("a\u00e9b\u4f60cdef");
    original.setBold(0, 4, true);
    original.setAttribute(1, 7, Text::UNDERLINE, true);
    original.setColorRange(3, 8, Color{0xff123456U});
    original.setHighlightRange(1, 7, YELLOW);
    original.setHighlightRange(8, 10, GREEN);

    Text restored;
    restored.setText(original.getText());
    ASSERT_TRUE(restored.deserializeStyleRuns(original.serializeStyleRuns()));
    EXPECT_EQ(original.getStyleRuns(), restored.getStyleRuns());
    EXPECT_EQ(original.getStyleRuns(), deserializeText(serializeText(original))->getStyleRuns());
    EXPECT_EQ(original.getStyleRuns(), original.cloneText()->getStyleRuns());
}

// The literal format: files without a highlight must not change, and what older versions read must stay as it is
TEST(Text, highlightIsWrittenInRecordsOfItsOwn) {
    Text text;
    text.setText("abcdefgh");
    text.setFont(XojFont("Sans", 12));
    text.setAttribute(0, 4, Text::UNDERLINE, true);
    text.setColorRange(4, 6, Color{0xffff0000U});
    const std::string before = "0-4:U2Fucw==:12:-:1;4-6:U2Fucw==:12:4294901760";
    EXPECT_EQ(text.serializeStyleRuns(), before);

    // Over runs of different styles: still one record
    text.setHighlightRange(0, 8, YELLOW);
    EXPECT_EQ(text.serializeStyleRuns(), before + ";h0-8:2164252774");
    text.setHighlightRange(0, 8, std::nullopt);
    EXPECT_EQ(text.serializeStyleRuns(), before);

    Text only;
    only.setText("abcdefgh");
    only.setHighlightRange(2, 3, YELLOW);
    EXPECT_EQ(only.serializeStyleRuns(), "h2-3:2164252774");
}

TEST(Text, damagedHighlightRecordsAreSkippedAlone) {
    for (const char* bad:
         {"h", "h0", "h0-2", "h0-2:", "h0-2:x", "h0-2:-", "h2-0:2164252774", "h2-2:2164252774", "h0-9:2164252774",
          "h0-2:4294967296", "h0-2:2164252774:1", "h-2:2164252774", "h0-:2164252774", "h0:2-2164252774",
          "h0-2:16769126", "h1-3:2164252774", "x0-2:2164252774", "h0-99999999999999999999999:1"}) {
        SCOPED_TRACE(bad);
        Text text;
        text.setText("ab\u00e9d");
        EXPECT_FALSE(text.deserializeStyleRuns(std::string("0-2:U2Fucw==:12:-:1;") + bad + ";h4-5:2164252774"));
        ASSERT_EQ(text.getStyleRuns().size(), 2U);
        EXPECT_EQ(text.getAttributesAtByteOffset(0), Text::UNDERLINE);
        EXPECT_FALSE(text.getHighlightAtByteOffset(0));
        EXPECT_EQ(text.getHighlightAtByteOffset(4), YELLOW);
    }
}

namespace {
LinkTargetPtr url(const char* address) { return std::make_shared<UrlTarget>(address); }
std::string base64(const std::string& text) {
    gchar* raw = g_base64_encode(reinterpret_cast<const guchar*>(text.data()), text.size());
    std::string result = raw;
    g_free(raw);
    return result;
}
/// One letter per byte: the first letter of the host of the link, or .
std::string linkMap(const Text& text) {
    std::string map;
    for (size_t i = 0; i < text.getText().size(); ++i) {
        const auto link = text.getLinkAtByteOffset(i);
        map += link ? link->toClipboardText().substr(std::string("url:https://").size(), 1) : ".";
    }
    return map;
}
}  // namespace

TEST(Text, linksFollowTheRulesOfTheOtherStyles) {
    Text text;
    text.setText("abcdefgh");
    EXPECT_FALSE(text.hasLinks());

    // The same place, not the same object, makes one run
    text.setLinkRange(0, 3, url("https://a.org"));
    text.setLinkRange(3, 8, url("https://a.org"));
    ASSERT_EQ(text.getStyleRuns().size(), 1U);
    text.setLinkRange(2, 4, url("https://b.org"));
    EXPECT_EQ(linkMap(text), "aabbaaaa");
    EXPECT_TRUE(text.hasLinks());
    EXPECT_EQ(text.getLink(), nullptr) << "the whole text box is not a link";

    text.setBold(1, 5, true);
    text.setColorRange(0, 3, Color{0xffff0000U});
    text.setColor(Color{0xff123456U});
    text.setFont(XojFont("Serif", 20));
    EXPECT_EQ(linkMap(text), "aabbaaaa");

    text.keepLinks([](const LinkTarget& t) { return t.toClipboardText() == "url:https://b.org"; });
    EXPECT_EQ(linkMap(text), "..bb....");
    text.setLinkRange(0, 8, nullptr);
    EXPECT_FALSE(text.hasLinks());
    EXPECT_TRUE(Text::isBold(text.getFontAtByteOffset(3)));
}

TEST(Text, linksSurviveCloneAndStream) {
    Text original;
    original.setText("a\u00e9b\u4f60cdef");
    original.setBold(0, 4, true);
    original.setHighlightRange(1, 7, YELLOW);
    // Everything that means something in the format of the styles, in XML or in markup
    original.setLinkRange(1, 7, url("https://a.org/?x=1;h0-3:7&y='\"<b>\\|\u00fc"));
    original.setLinkRange(8, 10, std::make_shared<PageTarget>(PageId{77}));
    const std::string data = serializeText(original);
    EXPECT_EQ(original.getStyleRuns(), deserializeText(data)->getStyleRuns());
    EXPECT_EQ(original.getStyleRuns(), original.cloneText()->getStyleRuns());
}

TEST(Text, linkedWordsAreWrittenInRecordsOfTheirOwn) {
    Text text;
    text.setText("abcdefgh");
    text.setFont(XojFont("Sans", 12));
    text.setAttribute(0, 4, Text::UNDERLINE, true);
    text.setHighlightRange(2, 4, YELLOW);
    const std::string before = text.serializeStyleRuns();
    ASSERT_TRUE(before.ends_with(";h2-4:2164252774"));

    const auto write = [](const LinkTarget&) { return std::string("https://a.org"); };
    text.setLinkRange(1, 7, url("https://a.org"));
    EXPECT_TRUE(text.serializeStyleRuns(write).ends_with(";h2-4:2164252774;l1-7:aHR0cHM6Ly9hLm9yZw=="))
            << "one record over all runs: " << text.serializeStyleRuns(write);
    EXPECT_EQ(text.serializeStyleRuns([](const LinkTarget&) { return std::string(); }).find('l'), std::string::npos)
            << "a link that leads nowhere is not written";
    text.setLinkRange(0, 8, nullptr);
    EXPECT_EQ(text.serializeStyleRuns(write), before);
}

TEST(Text, damagedLinkRecordsAreSkippedAlone) {
    const std::string good = base64("url:https://a.org");
    for (const std::string& bad: {std::string("l"),
                                  std::string("l0"),
                                  std::string("l0-2"),
                                  std::string("l0-2:"),
                                  std::string("l0-2:===="),
                                  std::string("l0-2:A==="),
                                  std::string("l0-2:QUJ"),
                                  std::string("l0-2:Q=JD"),
                                  std::string("l0-2:!!!!"),
                                  std::string("l0-2:QUJD:1"),
                                  "l2-0:" + good,
                                  "l2-2:" + good,
                                  "l0-9:" + good,
                                  "l-2:" + good,
                                  "l0-:" + good,
                                  "l1-3:" + good,
                                  "l0:2-" + good,
                                  "l0-99999999999999999999999:" + good,
                                  "L0-2:" + good,
                                  "l0-2:" + base64("nothing known"),
                                  "l0-2:" + base64("url:\xff\xfe"),
                                  "l0-2:" + base64(std::string("url:\0x", 6))}) {
        SCOPED_TRACE(bad);
        Text text;
        text.setText("ab\u00e9d");
        EXPECT_FALSE(text.deserializeStyleRuns("0-2:U2Fucw==:12:-:1;" + bad + ";l4-5:" + good));
        EXPECT_EQ(linkMap(text), "....a");
        EXPECT_EQ(text.getAttributesAtByteOffset(0), Text::UNDERLINE);
    }
}

TEST(Text, overlappingLinkRecordsGiveNoMoreRunsThanRecords) {
    Text text;
    text.setText(std::string(1000, 'x'));
    std::string styles;
    for (size_t i = 0; i < 500; ++i) {
        styles += (i ? ";l" : "l") + std::to_string(i) + "-1000:" + base64("url:https://" + std::to_string(i));
    }
    text.deserializeStyleRuns(styles);
    EXPECT_EQ(text.getStyleRuns().size(), 1U) << "the first one covers all others";
}

// Each record used to go through all runs: with twice the words, loading took four times as long
TEST(Text, manyLinkedAndHighlightedWordsLoadInOnePass) {
    const auto stylesOf = [](size_t words) {
        std::string styles;
        for (size_t i = 0; i < words; ++i) {
            const std::string range = std::to_string(4 * i) + "-" + std::to_string(4 * i + 2) + ":";
            styles += (i ? ";h" : "h") + range + "2164252774;l" + range + base64("url:https://" + std::to_string(i));
        }
        return styles;
    };
    const auto secondsFor = [&](size_t words) {
        Text text;
        text.setText(std::string(4 * words, 'x'));
        const auto styles = stylesOf(words);
        const gint64 start = g_get_monotonic_time();
        EXPECT_TRUE(text.deserializeStyleRuns(styles));
        EXPECT_EQ(text.serializeStyleRuns().empty(), false);
        EXPECT_EQ(text.getStyleRuns().size(), words);
        return static_cast<double>(g_get_monotonic_time() - start) * 1e-6;
    };
    // 100 000 words of an all-pairs algorithm are minutes, in one pass a fraction of a second
    EXPECT_LT(secondsFor(100000), 10.0);
}

TEST(Text, replacedWordsKeepTheLookOfTheRest) {
    Text text;
    text.setText("one two three two");
    text.setBold(4, 7, true);                         // the first "two"
    text.setColorRange(8, 13, Color(0xff00aa00U));    // "three"
    text.setLinkRange(12, 15, url("https://a.org"));  // "e t": it reaches into the second "two"
    EXPECT_EQ(text.replaceWords("two", "fünf"), 2U);
    EXPECT_EQ(text.getText(), "one fünf three fünf");  // ü has two bytes
    const auto& runs = text.getStyleRuns();
    ASSERT_EQ(runs.size(), 4U) << "one, three, its last letter, and the link up to the end";
    EXPECT_EQ(runs[0].start, 4U);
    EXPECT_EQ(runs[0].end, 9U);
    EXPECT_TRUE(Text::isBold(runs[0].font));
    EXPECT_EQ(runs[1].start, 10U);
    EXPECT_EQ(runs[1].color, Color(0xff00aa00U));
    EXPECT_EQ(text.getLinkAtByteOffset(13), nullptr);
    EXPECT_NE(text.getLinkAtByteOffset(14), nullptr);
    EXPECT_NE(text.getLinkAtByteOffset(15), nullptr) << "between the words";
    EXPECT_NE(text.getLinkAtByteOffset(16), nullptr);
    EXPECT_NE(text.getLinkAtByteOffset(20), nullptr) << "as the first letter which was replaced";
}

TEST(Text, replacedWordsCanBeLessAndMore) {
    const auto replaced = [](const char* words, const char* search, const char* by, size_t count) {
        Text text;
        text.setText(words);
        text.setBold(0, 1, true);
        EXPECT_EQ(text.replaceWords(search, by), count) << words;
        for (const auto& run: text.getStyleRuns()) {
            EXPECT_LT(run.start, run.end);
            EXPECT_LE(run.end, text.getText().size());
        }
        return text.getText();
    };
    EXPECT_EQ(replaced("aaa", "aa", "b", 1), "ba") << "from the start, and not over each other";
    EXPECT_EQ(replaced("aaa", "a", "aa", 3), "aaaaaa") << "what was put in is not looked at again";
    EXPECT_EQ(replaced("a.b", ".", "", 1), "ab") << "no pattern";
    EXPECT_EQ(replaced("abc", "abc", "", 1), "");
    EXPECT_EQ(replaced("abc", "x", "y", 0), "abc");
    EXPECT_EQ(replaced("abc", "", "y", 0), "abc");
}
