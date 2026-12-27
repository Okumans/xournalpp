/*
 * Xournal++
 *
 * Where links lead: addresses, pages that are moved, deleted and restored, copies, and the text forms of a target
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Element.h"
#include "model/Image.h"
#include "model/Link.h"
#include "model/LinkDestination.h"
#include "model/LinkTarget.h"
#include "model/Shape.h"
#include "model/Stroke.h"
#include "model/TexImage.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "util/serializing/BinObjectEncoding.h"
#include "util/serializing/ObjectInputStream.h"
#include "util/serializing/ObjectOutputStream.h"

#include "DocumentEdit.h"

namespace {
struct Notebook {
    DocumentHandler handler;
    Document doc{&handler};
    explicit Notebook(size_t pages) {
        for (size_t i = 0; i < pages; ++i) {
            doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(100, 100));
        }
    }
    LinkTargetPtr toPage(size_t n) const { return std::make_shared<PageTarget>(doc.getPage(n)->getId()); }
};

struct RecordingNavigator final: LinkNavigator {
    void openUrl(const std::string& url) override { did.push_back("url " + url); }
    void showPage(PageId page) override { did.push_back("page " + std::to_string(static_cast<uint64_t>(page))); }
    void showPdfDestination(const LinkDestination& d) override {
        did.push_back("pdf " + std::to_string(d.getPdfPage()));
    }
    std::vector<std::string> did;
};

std::vector<std::unique_ptr<Element>> oneOfEachKind() {
    std::vector<std::unique_ptr<Element>> all;
    all.push_back(std::make_unique<Stroke>());
    all.push_back(Shape::makeClosed(ShapeKind::Rectangle, {{10, 10}, 50, 30, 0}, Color(0xffff0000U), {}));
    auto image = std::make_unique<Image>();
    gsize size = 0;
    guchar* png = g_base64_decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==", &size);
    image->setImage(std::string(reinterpret_cast<const char*>(png), size));
    g_free(png);
    all.push_back(std::move(image));
    all.push_back(std::make_unique<TexImage>());
    all.push_back(std::make_unique<Text>());
    all.push_back(std::make_unique<Link>());
    return all;
}
}  // namespace

TEST(LinkTarget, pageLinkFollowsThePageWhereverItGoes) {
    Notebook n(3);
    const auto link = n.toPage(2);
    EXPECT_EQ(toLinkAddress(link, n.doc), "#page=3");
    EXPECT_EQ(link->describe(n.doc), "Go to page 3");

    // Moved to the front
    const PageRef page = n.doc.getPage(2);
    n.doc.deletePage(xoj::test::writeTo(n.doc), 2);
    n.doc.insertPage(xoj::test::writeTo(n.doc), page, 0);
    EXPECT_EQ(toLinkAddress(link, n.doc), "#page=1");

    // Deleted, and back by undo
    n.doc.deletePage(xoj::test::writeTo(n.doc), 0);
    EXPECT_EQ(toLinkAddress(link, n.doc), "");
    EXPECT_FALSE(link->isWithin(n.doc));
    EXPECT_EQ(link->describe(n.doc), "The page is not in this notebook");
    n.doc.insertPage(xoj::test::writeTo(n.doc), page, 1);
    EXPECT_EQ(toLinkAddress(link, n.doc), "#page=2");
}

TEST(LinkTarget, copyOfAPageIsAnotherPage) {
    Notebook n(1);
    const auto link = n.toPage(0);
    const PageRef copy(n.doc.getPage(0)->clone());
    EXPECT_NE(copy->getId(), n.doc.getPage(0)->getId());
    n.doc.insertPage(xoj::test::writeTo(n.doc), copy, 0);
    EXPECT_EQ(toLinkAddress(link, n.doc), "#page=2") << "the link leads to the original";
}

TEST(LinkTarget, anotherNotebookHasOtherPages) {
    Notebook a(2);
    Notebook b(2);
    EXPECT_FALSE(a.toPage(1)->isWithin(b.doc));
    EXPECT_TRUE(UrlTarget("https://example.org").isWithin(b.doc));
}

TEST(LinkTarget, pageIdsDiffer) {
    std::set<PageId> ids;
    for (int i = 0; i < 1000; ++i) {
        ids.insert(newPageId());
    }
    EXPECT_EQ(ids.size(), 1000u);
    EXPECT_FALSE(ids.contains(PageId::NONE));
}

TEST(LinkTarget, addressRoundTrip) {
    Notebook n(3);
    EXPECT_EQ(linkFromAddress("", n.doc), nullptr);
    for (const char* address:
         {"#page=1", "#page=3", "https://example.org/a?b=c&d='e'#f", "mailto:me@example.org", "http://見.香港/",
          "#page=x", "#page=", "#page=0", "#page=-1", "#page=1.5", "#section"}) {
        EXPECT_EQ(toLinkAddress(linkFromAddress(address, n.doc), n.doc), address);
    }
    EXPECT_TRUE(sameTarget(linkFromAddress("#page=2", n.doc), n.toPage(1)));
}

TEST(LinkTarget, pageThatDoesNotExistLeadsNowhere) {
    Notebook n(3);
    const auto link = linkFromAddress("#page=4", n.doc);
    ASSERT_NE(link, nullptr);
    EXPECT_FALSE(link->isWithin(n.doc));
    EXPECT_EQ(toLinkAddress(link, n.doc), "");
    n.doc.addPage(xoj::test::writeTo(n.doc), std::make_shared<XojPage>(100, 100));
    EXPECT_FALSE(link->isWithin(n.doc)) << "a page added later is not the page that was meant";
    // More than any number type holds: just a strange address
    EXPECT_EQ(toLinkAddress(linkFromAddress("#page=99999999999999999999999", n.doc), n.doc),
              "#page=99999999999999999999999");
}

TEST(LinkTarget, controlCharactersAreRemoved) {
    Notebook n(1);
    EXPECT_EQ(toLinkAddress(std::make_shared<UrlTarget>("https://a.org/\n\r\t\x01\x7f"
                                                        "b"),
                            n.doc),
              "https://a.org/b");
}

TEST(LinkTarget, followAsksTheNavigator) {
    Notebook n(1);
    RecordingNavigator nav;
    UrlTarget("https://example.org").follow(nav);
    n.toPage(0)->follow(nav);
    auto dest = std::make_shared<LinkDestination>();
    dest->setPdfPage(4);
    linkFromPdf(dest)->follow(nav);
    auto uri = std::make_shared<LinkDestination>();
    uri->setURI("https://example.com");
    linkFromPdf(uri)->follow(nav);
    EXPECT_EQ(nav.did,
              (std::vector<std::string>{"url https://example.org",
                                        "page " + std::to_string(static_cast<uint64_t>(n.doc.getPage(0)->getId())),
                                        "pdf 4", "url https://example.com"}));
    EXPECT_EQ(linkFromPdf(nullptr), nullptr);
}

TEST(LinkTarget, sameTarget) {
    Notebook n(2);
    const auto url = std::make_shared<UrlTarget>("https://example.org");
    EXPECT_TRUE(sameTarget(nullptr, nullptr));
    EXPECT_FALSE(sameTarget(url, nullptr));
    EXPECT_FALSE(sameTarget(nullptr, url));
    EXPECT_TRUE(sameTarget(url, std::make_shared<UrlTarget>("https://example.org")));
    EXPECT_FALSE(sameTarget(url, std::make_shared<UrlTarget>("https://example.com")));
    EXPECT_FALSE(sameTarget(url, n.toPage(0)));
    EXPECT_TRUE(sameTarget(n.toPage(0), n.toPage(0)));
    EXPECT_FALSE(sameTarget(n.toPage(0), n.toPage(1)));
}

TEST(LinkTarget, clipboardText) {
    Notebook n(1);
    const auto url = std::make_shared<UrlTarget>("https://example.org/page:1");
    EXPECT_TRUE(sameTarget(linkFromClipboardText(url->toClipboardText()), url));
    EXPECT_TRUE(sameTarget(linkFromClipboardText(n.toPage(0)->toClipboardText()), n.toPage(0)));
    for (const char* text: {"", "x", "page:", "page:x", "page:99999999999999999999999"}) {
        EXPECT_EQ(linkFromClipboardText(text), nullptr) << text;
    }
}

TEST(LinkTarget, completeAddress) {
    const std::vector<std::pair<const char*, const char*>> cases = {
            {"", ""},
            {"   ", ""},
            {" example.org ", "https://example.org"},
            {"https://example.org", "https://example.org"},
            {"HTTP://example.org", "HTTP://example.org"},
            {"example.org/a:b", "https://example.org/a:b"},
            {"localhost:8080/start", "https://localhost:8080/start"},
            {"example.org:443", "https://example.org:443"},
            {"//example.org/x", "https://example.org/x"},
            {"me@example.org", "mailto:me@example.org"},
            {"example.org/@me", "https://example.org/@me"},
            {"mailto:me@example.org", "mailto:me@example.org"},
            {"tel:112", "tel:112"},
            {"file:///tmp/a", "file:///tmp/a"},
            {"#page=2", "#page=2"},
    };
    for (const auto& [typed, complete]: cases) {
        EXPECT_EQ(completeAddress(typed), complete) << typed;
    }
}

TEST(LinkTarget, everyKindOfElementKeepsItsLinkInCopiesAndOnTheClipboard) {
    const LinkTargetPtr link = std::make_shared<UrlTarget>("https://example.org");
    for (const auto& e: oneOfEachKind()) {
        const int type = e->getType();
        EXPECT_EQ(e->getLink(), nullptr) << type;
        e->setLink(link);
        EXPECT_TRUE(sameTarget(e->clone()->getLink(), link)) << type;

        ObjectOutputStream out(new BinObjectEncoding());
        e->serialize(out);
        GString* str = out.stealData();
        const std::string bytes(str->str, str->len);
        g_string_free(str, true);
        ObjectInputStream in;  // Reads from the bytes themselves: they must outlive it
        ASSERT_TRUE(in.read(bytes.data(), bytes.size()));
        auto copies = oneOfEachKind();
        for (auto& copy: copies) {
            if (copy->getType() == e->getType()) {
                copy->readSerialized(in);
                EXPECT_TRUE(sameTarget(copy->getLink(), link)) << type;
            }
        }
    }
}

TEST(LinkTarget, commonLink) {
    Stroke a;
    Stroke b;
    a.setLink(std::make_shared<UrlTarget>("x"));
    b.setLink(std::make_shared<UrlTarget>("x"));
    const auto common = xoj::commonLink({&a, &b});
    ASSERT_TRUE(common.has_value());
    EXPECT_TRUE(sameTarget(*common, a.getLink()));
    b.setLink(nullptr);
    EXPECT_FALSE(xoj::commonLink({&a, &b}).has_value());
}
