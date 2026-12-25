/*
 * Xournal++
 *
 * Where the linked words of a text are, and which link is at a point of a page
 *
 * @license GNU GPLv2 or later
 */

#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "control/interaction/PageLinks.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Layer.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "view/LinkedWords.h"

using namespace xoj::view;

namespace {
LinkTargetPtr url(const std::string& host) { return std::make_shared<UrlTarget>("https://" + host); }
std::string name(const LinkTargetPtr& target) { return target ? target->toClipboardText().substr(12) : "-"; }

std::unique_ptr<Text> newText(const std::string& content, double x = 0, double y = 0) {
    auto text = std::make_unique<Text>();
    text->setFont(XojFont("Sans", 12));
    text->setText(content);
    text->move(x, y);
    return text;
}

/// Where Pango puts the character at the byte offset, in the coordinates of the text
xoj::util::Rectangle<double> charBox(const Text& text, int index) {
    PangoRectangle r;
    pango_layout_index_to_pos(text.createFilledPangoLayout().get(), index, &r);
    const double left = std::min(r.x, r.x + r.width);
    return {left / PANGO_SCALE, double(r.y) / PANGO_SCALE, double(std::abs(r.width)) / PANGO_SCALE,
            double(r.height) / PANGO_SCALE};
}
xoj::util::Point<double> middle(const Text& text, int index) {
    const auto r = charBox(text, index);
    return text.getTransformation() * xoj::util::Point<double>(r.x + r.width / 2, r.y + r.height / 2);
}
/// One letter per character: whether the middle of the character is in the link
std::string hits(const Text& text) {
    const auto words = linkedWordsOf(text);
    std::string result;
    for (size_t i = 0; i < text.getText().size(); ++i) {
        if ((static_cast<unsigned char>(text.getText()[i]) & 0xC0) == 0x80) {
            continue;  // inside a character
        }
        const auto p = middle(text, static_cast<int>(i));
        std::string found = ".";
        for (const auto& w: words) {
            if (w.contains(p)) {
                found = name(w.target).substr(0, 1);
            }
        }
        result += found;
    }
    return result;
}
}  // namespace

TEST(LinkedWords, exactlyOverTheWords) {
    auto text = newText("see here or there");
    EXPECT_TRUE(linkedWordsOf(*text).empty());
    text->setLinkRange(4, 8, url("a.org"));
    text->setLinkRange(12, 17, url("b.org"));
    EXPECT_EQ(hits(*text), "....aaaa....bbbbb");
    const auto words = linkedWordsOf(*text);
    ASSERT_EQ(words.size(), 2U);
    ASSERT_EQ(words[0].lines.size(), 1U);
    const auto first = charBox(*text, 4);
    const auto last = charBox(*text, 7);
    EXPECT_NEAR(words[0].lines[0].origin.x, first.x, 0.01);
    EXPECT_NEAR(words[0].lines[0].width, last.x + last.width - first.x, 0.01);
}

TEST(LinkedWords, severalStylesAreOneLine) {
    auto text = newText("see here or there");
    text->setLinkRange(4, 11, url("a.org"));
    text->setFontRange(6, 8, XojFont("Serif Bold", 30));
    text->setHighlightRange(7, 10, Color(0x80ffff00U));
    const auto words = linkedWordsOf(*text);
    ASSERT_EQ(words.size(), 1U);
    ASSERT_EQ(words[0].lines.size(), 1U) << "no gaps, no steps";
    EXPECT_EQ(hits(*text), "....aaaaaaa......");
    // As high as the largest font in the link, but not as other words of the line
    auto other = newText("see here or there");
    other->setLinkRange(4, 8, url("a.org"));
    other->setFontRange(12, 17, XojFont("Serif Bold", 30));
    EXPECT_LT(linkedWordsOf(*other)[0].lines[0].height, words[0].lines[0].height);
}

TEST(LinkedWords, wrappedAndSeparateLines) {
    auto text = newText("one two three four five six seven\neight nine");
    text->setLinkRange(4, 39, url("a.org"));
    text->setWrap(70);
    const auto words = linkedWordsOf(*text);
    ASSERT_EQ(words.size(), 1U);
    EXPECT_GE(words[0].lines.size(), 4U);
    for (size_t i = 1; i < words[0].lines.size(); ++i) {
        EXPECT_GT(words[0].lines[i].origin.y, words[0].lines[i - 1].origin.y);
    }
    EXPECT_FALSE(words[0].contains(middle(*text, 1)));
    EXPECT_TRUE(words[0].contains(middle(*text, 9)));
    EXPECT_TRUE(words[0].contains(middle(*text, 35)));
    EXPECT_FALSE(words[0].contains(middle(*text, 41)));
}

TEST(LinkedWords, rightToLeftAndMixedText) {
    // Hebrew letters of two bytes each between Latin ones
    auto text = newText("ab \u05d0\u05d1\u05d2\u05d3 cd");
    text->setLinkRange(5, 9, url("r.org"));
    EXPECT_EQ(hits(*text), "....rr....");
    ASSERT_EQ(linkedWordsOf(*text)[0].lines.size(), 1U);
    // From the Latin letters into the Hebrew ones: they are not next to each other
    text->setLinkRange(0, 15, nullptr);
    text->setLinkRange(1, 5, url("r.org"));
    EXPECT_EQ(hits(*text), ".rrr......");
    EXPECT_EQ(linkedWordsOf(*text)[0].lines.size(), 2U);
}

TEST(LinkedWords, followTheTransformation) {
    auto text = newText("see here or there", 30, 40);
    text->setLinkRange(4, 8, url("a.org"));
    text->scale(30, 40, 2, 2, 0, false);
    text->rotate(30, 40, std::numbers::pi / 6);
    EXPECT_EQ(hits(*text), "....aaaa.........");
    const auto line = linkedWordsOf(*text)[0].lines[0];
    EXPECT_NEAR(line.along.x, std::cos(std::numbers::pi / 6), 1e-6);
    EXPECT_NEAR(line.along.y, std::sin(std::numbers::pi / 6), 1e-6);
}

TEST(LinkedWords, noneWhileEditedAndForSpacesAtTheEndOfALine) {
    auto text = newText("one   \ntwo");
    text->setLinkRange(0, 3, url("a.org"));
    text->setInEditing(true);
    EXPECT_TRUE(linkedWordsOf(*text).empty());
    text->setLink(url("whole.org"));
    EXPECT_TRUE(xoj::interaction::linkLooksOf(*text).empty()) << "the editor draws the text";
    text->setInEditing(false);
    EXPECT_EQ(xoj::interaction::linkLooksOf(*text).size(), 2U);
}

TEST(LinkedWords, thousandsInOnePass) {
    std::string content;
    for (int i = 0; i < 5000; ++i) {
        content += "word ";
    }
    auto text = newText(content);
    std::vector<Text::StyleRun> runs;
    for (size_t i = 0; i < 5000; ++i) {
        runs.push_back({.start = 5 * i, .end = 5 * i + 4, .font = text->getFont(), .link = url(std::to_string(i))});
    }
    text->setStyleRuns(std::move(runs));
    text->setWrap(500);
    const gint64 start = g_get_monotonic_time();
    EXPECT_EQ(linkedWordsOf(*text).size(), 5000U);
    EXPECT_LT(static_cast<double>(g_get_monotonic_time() - start) * 1e-6, 5.0);
}

class PageLinksTest: public ::testing::Test {
protected:
    std::string at(const xoj::util::Point<double>& p) {
        const auto link = links.at(doc, page, p.x, p.y, 1.0);
        return link ? name(link->target) : "-";
    }
    template <class T>
    T* add(std::unique_ptr<T> e) {
        T* raw = e.get();
        page->getSelectedLayer()->addElement(std::move(e));
        links.elementsChanged();
        return raw;
    }
    DocumentHandler handler;
    Document doc{&handler};
    PageRef page = std::make_shared<XojPage>(400, 400);
    xoj::interaction::PageLinks links;
};

TEST_F(PageLinksTest, wordsWinOverTheirTextBox) {
    Text* text = add(newText("see here or there", 50, 50));
    EXPECT_EQ(at(middle(*text, 5)), "-");
    text->setLinkRange(4, 8, url("words"));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*text, 5)), "words");
    EXPECT_EQ(at(middle(*text, 1)), "-");
    text->setLink(url("box"));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*text, 5)), "words");
    EXPECT_EQ(at(middle(*text, 1)), "box");
    const auto found = links.at(doc, page, middle(*text, 5).x, middle(*text, 5).y, 1.0);
    ASSERT_TRUE(found);
    EXPECT_TRUE(found->isObject);
    ASSERT_TRUE(found->look);
}

TEST_F(PageLinksTest, aLinkOnTopWinsOverCoveredWords) {
    Text* below = add(newText("see here or there", 50, 50));
    below->setLinkRange(0, 17, url("below"));
    Text* above = add(newText("see here or there", 50, 50));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*below, 5)), "below") << "what is not a link hides none";
    above->setLink(url("above"));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*below, 5)), "above");
    above->setLink(nullptr);
    above->setLinkRange(4, 8, url("words"));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*below, 5)), "words");
    EXPECT_EQ(at(middle(*below, 1)), "below");
}

TEST_F(PageLinksTest, wordsOfTheLabelOfARotatedShape) {
    auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{200, 200}, 200, 80, 0.7}, Color(0xffff0000U), {});
    auto text = newText("see here or there");
    text->setLinkRange(4, 8, url("label"));
    shape->setLabel(std::move(text));
    Shape* s = add(std::move(shape));
    EXPECT_EQ(at(middle(*s->getLabel(), 5)), "label");
    EXPECT_EQ(at(middle(*s->getLabel(), 1)), "-");
    s->setLink(url("shape"));
    links.elementsChanged();
    EXPECT_EQ(at(middle(*s->getLabel(), 5)), "label");
    EXPECT_EQ(at(middle(*s->getLabel(), 1)), "shape");
    s->setLabelInEditing(true);
    links.elementsChanged();
    EXPECT_EQ(at(middle(*s->getLabel(), 5)), "shape");
}

TEST_F(PageLinksTest, hiddenLayersHaveNoLinks) {
    Text* text = add(newText("see here or there", 50, 50));
    text->setLinkRange(4, 8, url("words"));
    page->getSelectedLayer()->setVisible(false);
    links.pageChanged();
    EXPECT_EQ(at(middle(*text, 5)), "-");
}
