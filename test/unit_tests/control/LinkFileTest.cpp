/*
 * Xournal++
 *
 * Links of elements in the file: the `url` attribute
 *
 * @license GNU GPLv2 or later
 */

#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <config-test.h>
#include <gtest/gtest.h>

#include "control/xojfile/LoadHandler.h"
#include "control/xojfile/SaveHandler.h"
#include "control/xojfile/XojExportHandler.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Layer.h"
#include "model/Link.h"
#include "model/LinkTarget.h"
#include "model/Point.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/OutputStream.h"

#include "DocumentEdit.h"
#include "filesystem.h"

namespace {
class StringOutputStream: public OutputStream {
public:
    using OutputStream::write;
    void write(const char* data, size_t len) override { text.append(data, len); }
    void close() override {}
    std::string text;
};

struct Notebook {
    DocumentHandler handler;
    Document doc{&handler};
    explicit Notebook(size_t pages) {
        for (size_t i = 0; i < pages; ++i) {
            auto page = std::make_shared<XojPage>(200, 200);
            page->getSelectedLayer();  // makes the first layer
            doc.addPage(xoj::test::writeTo(doc), std::move(page));
        }
    }
    void add(std::unique_ptr<Element> e, const char* address, size_t page = 0) {
        e->setLink(linkFromAddress(address, doc));
        doc.getPage(page)->getLayers()[0]->addElement(xoj::test::writeTo(*doc.getPage(page)->getLayers()[0]),
                                                      std::move(e));
    }
};

std::unique_ptr<Stroke> newStroke() {
    auto s = std::make_unique<Stroke>();
    s->setWidth(2);
    s->addPoint(Point(10, 10));
    s->addPoint(Point(50, 10));
    return s;
}

std::unique_ptr<Text> newText(const char* content) {
    auto t = std::make_unique<Text>();
    t->setText(content);
    t->setFont(XojFont("Sans", 12));
    return t;
}

template <class Handler = SaveHandler>
std::string xmlOf(const Document& doc) {
    Handler h;
    h.prepareSave(&doc, {});
    StringOutputStream out;
    h.saveTo(&out);
    return out.text;
}

/// An uncompressed file: the reader takes those too
std::unique_ptr<Document> load(const std::string& xml) {
    gchar* raw = g_dir_make_tmp("xpp-link-XXXXXX", nullptr);
    const fs::path dir(raw);
    g_free(raw);
    const fs::path file = dir / "test.xopp";
    std::ofstream(file, std::ios::binary) << xml;
    std::unique_ptr<Document> doc;
    EXPECT_NO_THROW(doc = LoadHandler{}.loadDocument(file)) << xml;
    fs::remove_all(dir);
    return doc;
}

std::vector<std::string> addressesOf(const Document& doc, size_t page = 0) {
    std::vector<std::string> res;
    for (const Layer* l: std::as_const(*doc.getPage(page)).getLayersView()) {
        for (const Element* e: l->getElementsView()) {
            res.push_back(toLinkAddress(e->getLink(), doc));
        }
    }
    return res;
}

std::string withElement(const std::string& element) {
    return "<?xml version=\"1.0\" standalone=\"no\"?>\n<xournal creator=\"test\" fileversion=\"5\">\n"
           "<page width=\"200\" height=\"200\"><background type=\"solid\" color=\"#ffffffff\" style=\"plain\"/>"
           "<layer>" +
           element + "</layer></page></xournal>";
}
constexpr const char* STROKE_ATTRIBUTES = R"(tool="pen" color="#000000ff" width="2" capStyle="round")";
}  // namespace

TEST(LinkFile, everyKindOfElementRoundTrips) {
    Notebook n(3);
    n.add(newStroke(), "https://example.org/stroke");
    n.add(Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 50, 30, 0}, Color(0xffff0000U), {}), "#page=2");
    n.add(newText("linked"), "#page=3");
    n.add(newStroke(), "");
    auto link = std::make_unique<Link>();
    link->setText("site");
    n.add(std::move(link), "https://example.org/?a='b'&c=\"d\"<e>");

    const auto xml = xmlOf(n.doc);
    const auto again = load(xml);
    ASSERT_NE(again, nullptr);
    EXPECT_EQ(addressesOf(*again), addressesOf(n.doc));
    EXPECT_EQ(addressesOf(*again), (std::vector<std::string>{"https://example.org/stroke", "#page=2", "#page=3", "",
                                                             "https://example.org/?a='b'&c=\"d\"<e>"}));
    EXPECT_EQ(xmlOf(*again), xml);
}

TEST(LinkFile, imageAndFormula) {
    const std::string png =
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==";
    const auto doc = load(
            withElement(R"(<image left="1" top="2" right="30" bottom="40" url="https://a.org">)" + png + "</image>"));
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(addressesOf(*doc), std::vector<std::string>{"https://a.org"});
    EXPECT_EQ(addressesOf(*load(xmlOf(*doc))), std::vector<std::string>{"https://a.org"});
}

TEST(LinkFile, numberOfThePageIsThatOfTheTimeOfSaving) {
    Notebook n(3);
    n.add(newStroke(), "#page=3");
    n.doc.deletePage(xoj::test::writeTo(n.doc), 1);
    EXPECT_EQ(addressesOf(*load(xmlOf(n.doc))), std::vector<std::string>{"#page=2"});
    n.doc.deletePage(xoj::test::writeTo(n.doc), 1);
    EXPECT_EQ(xmlOf(n.doc).find("url="), std::string::npos) << "a link that leads nowhere is not written";
}

TEST(LinkFile, withoutLinksNothingIsWritten) {
    Notebook n(1);
    n.add(newStroke(), "");
    n.add(newText("text"), "");
    EXPECT_EQ(xmlOf(n.doc).find("url"), std::string::npos);
}

TEST(LinkFile, damagedValues) {
    const std::string points = ">1 1 9 9</stroke>";
    const auto one = [&](const std::string& attribute) {
        const auto doc = load(withElement(std::string("<stroke ") + STROKE_ATTRIBUTES + " " + attribute + points));
        return doc ? addressesOf(*doc) : std::vector<std::string>{"not loaded"};
    };
    EXPECT_EQ(one("url=\"\""), std::vector<std::string>{""});
    EXPECT_EQ(one("url=\"#page=0\""), std::vector<std::string>{"#page=0"});
    EXPECT_EQ(one("url=\"#page=7\""), std::vector<std::string>{""}) << "no such page";
    EXPECT_EQ(one("url=\"#page=1\""), std::vector<std::string>{"#page=1"});
    EXPECT_EQ(one("url=\"&lt;b&gt;&amp;'&#10;x\""), std::vector<std::string>{"<b>&'x"});
}

TEST(LinkFile, linkBelongsToItsElementOnly) {
    const std::string a = std::string("<stroke ") + STROKE_ATTRIBUTES;
    const auto doc = load(withElement(a + " url=\"https://a.org\">1 1 9 9</stroke>" + a + ">2 2 9 9</stroke>"));
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(addressesOf(*doc), (std::vector<std::string>{"https://a.org", ""}));
}

TEST(LinkFile, xournalFormatHasNoLinksOnOrdinaryElements) {
    Notebook n(1);
    n.add(newStroke(), "https://example.org");
    EXPECT_EQ(xmlOf<XojExportHandler>(n.doc).find("url="), std::string::npos);
}

namespace {
const Text& textOf(const Document& doc) {
    const Element* e = std::as_const(*doc.getPage(0)).getLayersView()[0]->getElementsView()[0];
    return e->getType() == ELEMENT_SHAPE ? *static_cast<const Shape*>(e)->getLabel() : static_cast<const Text&>(*e);
}
std::string wordAddress(const Document& doc, size_t offset) {
    return toLinkAddress(textOf(doc).getLinkAtByteOffset(offset), doc);
}
}  // namespace

TEST(LinkFile, wordsOfATextAndOfALabel) {
    for (const bool label: {false, true}) {
        SCOPED_TRACE(label ? "label" : "text");
        Notebook n(3);
        auto text = newText("see here or there");
        text->setLinkRange(4, 8, linkFromAddress("https://example.org/?a='b';h0-2:1&c=\"d\"<\u00fc>", n.doc));
        text->setLinkRange(12, 17, linkFromAddress("#page=3", n.doc));
        if (label) {
            auto shape = Shape::makeClosed(ShapeKind::Rectangle, {{100, 100}, 150, 30, 0}, Color(0xffff0000U), {});
            shape->setLabel(std::move(text));
            n.add(std::move(shape), "");
        } else {
            n.add(std::move(text), "");
        }
        const auto xml = xmlOf(n.doc);
        const auto again = load(xml);
        ASSERT_NE(again, nullptr);
        EXPECT_EQ(wordAddress(*again, 0), "");
        EXPECT_EQ(wordAddress(*again, 5), "https://example.org/?a='b';h0-2:1&c=\"d\"<\u00fc>");
        EXPECT_EQ(wordAddress(*again, 13), "#page=3");
        EXPECT_EQ(xmlOf(*again), xml);

        // The number is that of the time of saving, and there is none for a page that is gone
        n.doc.deletePage(xoj::test::writeTo(n.doc), 1);
        EXPECT_EQ(wordAddress(*load(xmlOf(n.doc)), 13), "#page=2");
        n.doc.deletePage(xoj::test::writeTo(n.doc), 1);
        EXPECT_EQ(wordAddress(*load(xmlOf(n.doc)), 13), "");
        EXPECT_NE(wordAddress(*load(xmlOf(n.doc)), 5), "");

        EXPECT_NE(xml.find("l4-8:"), std::string::npos);
        EXPECT_EQ(xmlOf<XojExportHandler>(n.doc).find("l4-8:"), std::string::npos) << "Xournal has no such thing";
    }
}

// A page target is 8 characters of base64 or more, whatever number it names: the page must not be made for it
TEST(LinkFile, wordsLinkedToPagesThatDoNotExist) {
    gchar* encoded = g_base64_encode(reinterpret_cast<const guchar*>("#page=99999999999"), 17);
    const auto doc =
            load(withElement(std::string(R"(<text font="Sans" size="12" x="1" y="1" color="black" styles="l0-2:)") +
                             encoded + R"(">some words</text>)"));
    g_free(encoded);
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getPageCount(), 1U);
    ASSERT_NE(textOf(*doc).getLinkAtByteOffset(0), nullptr);
    EXPECT_EQ(wordAddress(*doc, 0), "");
}
