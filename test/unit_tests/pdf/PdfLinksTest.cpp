/*
 * Xournal++
 *
 * The links of elements in an exported PDF, read back with poppler
 *
 * @license GNU GPLv2 or later
 */

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include <cairo-pdf.h>
#include <config-features.h>
#include <config-test.h>
#include <gtest/gtest.h>

#include "control/ExportHelper.h"
#include "control/OutputSource.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/Element.h"
#include "model/Layer.h"
#include "model/LinkDestination.h"
#include "model/LinkTarget.h"
#include "model/Point.h"
#include "model/Stroke.h"
#include "model/Text.h"
#include "model/XojPage.h"
#include "pdf/base/PdfLinks.h"
#include "pdf/base/PdfWords.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfPage.h"
#include "util/raii/CairoWrappers.h"

#include "DocumentEdit.h"
#include "PdfFromObjects.h"
#include "filesystem.h"

namespace {
constexpr double WIDTH = 200;
constexpr double HEIGHT = 260;

struct TempDir {
    fs::path dir;
    TempDir() {
        gchar* raw = g_dir_make_tmp("xpp-pdflinks-XXXXXX", nullptr);
        dir = fs::path(raw);
        g_free(raw);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

void addLayerTo(XojPage& page) { page.addLayer(xoj::test::writeTo(page), new Layer()); }

struct Notebook {
    DocumentHandler handler;
    Document doc{&handler};

    void addPages(size_t count) {
        for (size_t i = 0; i < count; ++i) {
            doc.addPage(xoj::test::writeTo(doc), std::make_shared<XojPage>(WIDTH, HEIGHT));
        }
    }
    /// A line from (40, 60) to (120, 60), 10 wide
    void link(size_t page, const LinkTargetPtr& target, size_t layer = 0) {
        const PageRef p = doc.getPage(page);
        while (p->getLayerCount() <= layer) {
            addLayerTo(*p);
        }
        auto stroke = std::make_unique<Stroke>();
        stroke->setWidth(10);
        stroke->addPoint(Point(40, 60));
        stroke->addPoint(Point(120, 60));
        stroke->setLink(target);
        p->getLayers()[layer]->addElement(xoj::test::writeTo(*p->getLayers()[layer]), std::move(stroke));
    }
    /// "see here or there" at (20, 100), of which "here" is linked
    void linkWords(size_t page, const LinkTargetPtr& target, double angle = 0) {
        auto text = std::make_unique<Text>();
        text->setText("see here or there");
        text->setLinkRange(4, 8, target);
        text->move(20, 100);
        text->rotate(20, 100, angle);
        doc.getPage(page)->getSelectedLayer()->addElement(xoj::test::writeTo(*doc.getPage(page)->getSelectedLayer()),
                                                          std::move(text));
    }
    /// The middle of a character of the text above
    xoj::util::Point<double> middleOf(size_t page, int index) const {
        const auto& text = static_cast<const Text&>(*doc.getPage(page)->getSelectedLayer()->getElementsView().back());
        PangoRectangle r;
        pango_layout_index_to_pos(text.createFilledPangoLayout().get(), index, &r);
        return text.getTransformation() *
               xoj::util::Point<double>((r.x + 0.5 * r.width) / PANGO_SCALE, (r.y + 0.5 * r.height) / PANGO_SCALE);
    }
    LinkTargetPtr toPage(size_t n) const { return std::make_shared<PageTarget>(doc.getPage(n)->getId()); }
};

LinkTargetPtr url(const char* address) { return std::make_shared<UrlTarget>(address); }

struct Found {
    std::string target;
    XojPdfRectangle bounds;
};

/// Where the links of a page of a PDF lead: the address, or "page 2"
std::vector<Found> linksIn(const fs::path& path, size_t page) {
    Notebook out;
    EXPECT_TRUE(out.doc.readPdf(path, true, false)) << path;
    std::vector<Found> res;
    const auto pdfPage = out.doc.getPdfPage(page);
    if (!pdfPage) {
        return res;
    }
    for (const auto& link: pdfPage->getLinks()) {
        if (const auto dest = link.action ? link.action->getDestination() : nullptr) {
            res.push_back({dest->getURI().value_or("page " + std::to_string(dest->getPdfPage() + 1)), link.bounds});
        }
    }
    return res;
}

std::vector<std::string> targetsIn(const fs::path& path, size_t page) {
    std::vector<std::string> res;
    for (const auto& l: linksIn(path, page)) {
        res.push_back(l.target);
    }
    std::sort(res.begin(), res.end());
    return res;
}

void expectOnTheLine(const XojPdfRectangle& r, double tolerance = 7) {
    EXPECT_NEAR(std::min(r.x1, r.x2), 40, tolerance);
    EXPECT_NEAR(std::max(r.x1, r.x2), 120, tolerance);
    EXPECT_NEAR(std::min(r.y1, r.y2), 60, tolerance);
    EXPECT_NEAR(std::max(r.y1, r.y2), 60, tolerance);
}

void exportTo(Document& doc, const fs::path& path, const char* range = nullptr, const char* layers = nullptr,
              bool progressive = false, PdfExportBackend backend = PdfExportBackend::DEFAULT) {
    ASSERT_NO_THROW(ExportHelper::exportPdf(OutputSource::headless(doc), path, range, layers, EXPORT_BACKGROUND_ALL,
                                            progressive, backend));
}

/// A PDF of two pages, each with a link of its own
void makePdf(const fs::path& path) {
    xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create(path.string().c_str(), WIDTH, HEIGHT),
                                        xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    for (int i = 0; i < 2; ++i) {
        cairo_tag_begin(cr.get(), CAIRO_TAG_LINK, "rect=[10 200 50 20] uri='https://background.org'");
        cairo_tag_end(cr.get(), CAIRO_TAG_LINK);
        cairo_rectangle(cr.get(), 10, 200, 50, 20);
        cairo_fill(cr.get());
        cairo_show_page(cr.get());
    }
}

/// What a click there follows: poppler lists the topmost link first
std::string targetAt(const std::vector<Found>& links, const xoj::util::Point<double>& p) {
    for (const auto& [target, r]: links) {
        if (std::min(r.x1, r.x2) <= p.x && p.x <= std::max(r.x1, r.x2) && std::min(r.y1, r.y2) <= p.y &&
            p.y <= std::max(r.y1, r.y2)) {
            return target;
        }
    }
    return "-";
}

using Targets = std::vector<std::string>;
}  // namespace

TEST(PdfLinks, toUri) {
    using xoj::pdf::toUri;
    EXPECT_EQ(toUri("https://example.org/a?b=c&d=%20#e"), "https://example.org/a?b=c&d=%20#e");
    EXPECT_EQ(toUri("https://example.org/a b"), "https://example.org/a%20b");
    EXPECT_EQ(toUri("https://example.org/é"), "https://example.org/%C3%A9");
    EXPECT_EQ(toUri("a<b>\"\\^`{|}'()"), "a%3Cb%3E%22%5C%5E%60%7B%7C%7D'()");
}

TEST(PdfLinks, linksOfElementsAreClickable) {
    TempDir tmp;
    Notebook n;
    n.addPages(3);
    n.link(0, url("https://example.org"));
    n.link(0, n.toPage(2));
    n.link(2, n.toPage(0));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    EXPECT_EQ(targetsIn(out, 0), (Targets{"https://example.org", "page 3"}));
    EXPECT_EQ(targetsIn(out, 1), Targets{});
    EXPECT_EQ(targetsIn(out, 2), Targets{"page 1"});
    for (const auto& l: linksIn(out, 0)) {
        expectOnTheLine(l.bounds);
    }
}

TEST(PdfLinks, strangeAddresses) {
    TempDir tmp;
    for (const char* address:
         {"https://example.org/it's", "https://example.org/'uri='x", "https://example.org/a_(b)", "https://a.org/a\\b",
          "https://a.org/)(", "https://a.org/(", "https://例え.jp/ü", "https://a.org/' rect=[1 2 3 4] page=9 '"}) {
        Notebook n;
        n.addPages(1);
        n.link(0, url(address));
        const auto out = tmp.dir / "out.pdf";
        exportTo(n.doc, out);
        const auto found = linksIn(out, 0);
        ASSERT_EQ(found.size(), 1u) << address;
        std::string expected = xoj::pdf::toUri(address);
        if (std::string(address).ends_with("(")) {  // does not close: must not be left open in the file
            for (const auto& [from, to]: {std::pair("(", "%28"), std::pair(")", "%29")}) {
                for (size_t at; (at = expected.find(from)) != std::string::npos;) {
                    expected.replace(at, 1, to);
                }
            }
        }
        EXPECT_EQ(found[0].target, expected);
        expectOnTheLine(found[0].bounds);
    }
}

TEST(PdfLinks, partOfTheNotebook) {
    TempDir tmp;
    Notebook n;
    n.addPages(4);
    n.link(1, n.toPage(0));
    n.link(1, n.toPage(3));
    n.link(1, url("https://example.org"));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out, "2,4");
    EXPECT_EQ(targetsIn(out, 0), (Targets{"https://example.org", "page 2"})) << "page 1 is not exported";
}

TEST(PdfLinks, layerByLayer) {
    TempDir tmp;
    Notebook n;
    n.addPages(2);
    n.link(0, url("https://example.org/1"), 0);
    n.link(0, n.toPage(1), 1);
    n.link(1, n.toPage(0));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out, nullptr, nullptr, true);
    EXPECT_EQ(targetsIn(out, 0), Targets{"https://example.org/1"});
    EXPECT_EQ(targetsIn(out, 1), (Targets{"https://example.org/1", "page 3"}));
    EXPECT_EQ(targetsIn(out, 2), Targets{"page 1"});
}

TEST(PdfLinks, onlyTheLayersExported) {
    TempDir tmp;
    Notebook n;
    n.addPages(1);
    n.link(0, url("https://example.org/1"), 0);
    n.link(0, url("https://example.org/2"), 1);
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out, nullptr, "2");
    EXPECT_EQ(targetsIn(out, 0), Targets{"https://example.org/2"});
    n.doc.getPage(0)->getLayers()[1]->setVisible(xoj::test::writeTo(*n.doc.getPage(0)->getLayers()[1]), false);
    exportTo(n.doc, out);
    EXPECT_EQ(targetsIn(out, 0), Targets{"https://example.org/1"});
}

TEST(PdfLinks, linkedWords) {
    TempDir tmp;
    Notebook n;
    n.addPages(2);
    n.linkWords(0, url("https://example.org/'(<>&"));
    n.linkWords(1, n.toPage(0));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    auto links = linksIn(out, 0);
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(targetAt(links, n.middleOf(0, 5)), links[0].target);
    EXPECT_EQ(targetAt(links, n.middleOf(0, 1)), "-");
    EXPECT_EQ(targetAt(links, n.middleOf(0, 13)), "-");
    EXPECT_EQ(targetAt(linksIn(out, 1), n.middleOf(1, 5)), "page 1");

    exportTo(n.doc, out, "2");
    EXPECT_EQ(targetsIn(out, 0), Targets{}) << "page 1 is not exported";

    n.doc.getPage(0)->getSelectedLayer()->getElements()[0]->setLink(url("https://box.org"));
    exportTo(n.doc, out);
    links = linksIn(out, 0);
    EXPECT_EQ(targetAt(links, n.middleOf(0, 5)).substr(0, 19), "https://example.org");
    EXPECT_EQ(targetAt(links, n.middleOf(0, 1)), "https://box.org");
}

TEST(PdfLinks, slantedLinkedWordsDoNotCoverTheirNeighbours) {
    TempDir tmp;
    Notebook n;
    n.addPages(1);
    n.linkWords(0, url("https://example.org"), 0.7);
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    const auto links = linksIn(out, 0);
    for (const int index: {4, 5, 6, 7}) {
        EXPECT_EQ(targetAt(links, n.middleOf(0, index)), "https://example.org") << index;
    }
    EXPECT_EQ(targetAt(links, n.middleOf(0, 1)), "-");
    EXPECT_EQ(targetAt(links, n.middleOf(0, 12)), "-");
}

#ifdef ENABLE_QPDF
TEST(PdfLinks, linkedWordsOverAPdf) {
    TempDir tmp;
    const auto background = tmp.dir / "background.pdf";
    makePdf(background);
    Notebook n;
    ASSERT_TRUE(n.doc.readPdf(background, true, false));
    n.linkWords(0, url("https://example.org"));
    n.linkWords(1, n.toPage(0));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    EXPECT_EQ(targetsIn(out, 0), (Targets{"https://background.org", "https://example.org"}));
    EXPECT_EQ(targetAt(linksIn(out, 0), n.middleOf(0, 5)), "https://example.org");
    EXPECT_EQ(targetAt(linksIn(out, 1), n.middleOf(1, 5)), "page 1");
    exportTo(n.doc, out, "2");
    EXPECT_EQ(targetsIn(out, 0), Targets{"https://background.org"});
}

TEST(PdfLinks, overAPdf) {
    TempDir tmp;
    const auto background = tmp.dir / "background.pdf";
    makePdf(background);
    Notebook n;
    ASSERT_TRUE(n.doc.readPdf(background, true, false));
    ASSERT_EQ(n.doc.getPageCount(), 2u);
    // An empty page between the two, and the first PDF page once more at the end
    n.doc.insertPage(xoj::test::writeTo(n.doc), std::make_shared<XojPage>(WIDTH, HEIGHT), 1);
    n.doc.insertPage(xoj::test::writeTo(n.doc), PageRef(n.doc.getPage(0)->clone()), 3);
    n.link(0, url("https://example.org"));
    n.link(0, n.toPage(3));
    n.link(1, n.toPage(2));
    n.link(3, n.toPage(1));

    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    EXPECT_EQ(targetsIn(out, 0), (Targets{"https://background.org", "https://example.org", "page 4"}));
    EXPECT_EQ(targetsIn(out, 1), Targets{"page 3"});
    EXPECT_EQ(targetsIn(out, 2), Targets{"https://background.org"});
    EXPECT_EQ(targetsIn(out, 3), (Targets{"https://background.org", "page 2"})) << "copies have their own links";
    for (size_t page: {0u, 1u, 3u}) {
        for (const auto& l: linksIn(out, page)) {
            if (l.target != "https://background.org") {
                expectOnTheLine(l.bounds);
            }
        }
    }

    exportTo(n.doc, out, "3-4");
    EXPECT_EQ(targetsIn(out, 0), Targets{"https://background.org"});
    EXPECT_EQ(targetsIn(out, 1), Targets{"https://background.org"}) << "page 2 is not exported";

    exportTo(n.doc, out, nullptr, nullptr, false, PdfExportBackend::CAIRO);
    EXPECT_EQ(targetsIn(out, 0), (Targets{"https://example.org", "page 4"}));
}
TEST(PdfLinks, aLineUnderWordsOfThePdfLinksTheWords) {
    TempDir tmp;
    const auto background = tmp.dir / "background.pdf";
    {
        xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create(background.string().c_str(), WIDTH, HEIGHT),
                                            xoj::util::adopt);
        xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        cairo_select_font_face(cr.get(), "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr.get(), 20);
        cairo_move_to(cr.get(), 20, 50);
        cairo_show_text(cr.get(), "a line further up");
        cairo_move_to(cr.get(), 20, 100);
        cairo_show_text(cr.get(), "some words here");
        cairo_show_page(cr.get());
    }
    Notebook n;
    ASSERT_TRUE(n.doc.readPdf(background, true, false));
    const auto lines = n.doc.getPdfPage(0)->selectTextLines({20, 95, 100, 98}, XojPdfPageSelectionStyle::Area).rects;
    ASSERT_FALSE(lines.empty());
    const auto full = n.doc.getPdfPage(0)->selectTextLines({0, 60, 200, 130}, XojPdfPageSelectionStyle::Area).rects;
    ASSERT_FALSE(full.empty());
    const double bottom = std::max(full[0].y1, full[0].y2);

    const auto underline = [&](double y) {
        auto stroke = std::make_unique<Stroke>();
        stroke->setToolType(StrokeTool::HIGHLIGHTER);
        stroke->setWidth(1);
        stroke->addPoint(Point(20, y));
        stroke->addPoint(Point(100, y));
        stroke->setLink(url("https://example.org"));
        return stroke;
    };
    const auto pdfPage = n.doc.getPdfPage(0);
    EXPECT_FALSE(xoj::pdf::wordsAbove(*underline(bottom + 30), *pdfPage)) << "moved away";
    EXPECT_FALSE(xoj::pdf::wordsAbove(*underline(bottom - 6), *pdfPage)) << "strikes the words through";
    const auto words = xoj::pdf::wordsAbove(*underline(bottom), *pdfPage);
    ASSERT_TRUE(words);
    EXPECT_GT(words->height, 10);
    EXPECT_LT(words->height, 35) << "one line only";

    n.doc.getPage(0)->getSelectedLayer()->addElement(xoj::test::writeTo(*n.doc.getPage(0)->getSelectedLayer()),
                                                     underline(bottom));
    const auto out = tmp.dir / "out.pdf";
    exportTo(n.doc, out);
    EXPECT_EQ(targetAt(linksIn(out, 0), {60, bottom - 8}), "https://example.org");
    EXPECT_EQ(targetAt(linksIn(out, 0), {60, 45}), "-");
}
#endif

// The bookmarks of the PDF in an export: the same from both exporters

namespace {
/// Three pages. "Part 1" (page 1) > "Section 1.1" (page 2); "Chapter", a heading without a target > "A" (page 1) > "B"
/// (page 3), and "C" (page 2); "Web", an address; "Part 2" (page 2, closed) > "Section 2.1" (page 3)
void openPdfWithBookmarks(Document& doc) {
    const std::string page = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 260] >>";
    ASSERT_TRUE(doc.readPdf(
            {}, true, true,
            std::make_unique<std::string>(*xoj::test::pdfFromObjects({
                    "<< /Type /Catalog /Pages 2 0 R /Outlines 6 0 R "
                    "/Names << /Dests << /Names [(one) [3 0 R /Fit] (two) [4 0 R /Fit]] >> >> >>",
                    "<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 >>",
                    page,
                    page,
                    page,
                    "<< /Type /Outlines /First 7 0 R /Last 14 0 R /Count 8 >>",
                    "<< /Title (Part 1) /Parent 6 0 R /Next 9 0 R /First 8 0 R /Last 8 0 R /Count 1 "
                    "/Dest (one) >>",
                    "<< /Title (Section 1.1) /Parent 7 0 R /Dest (two) >>",
                    "<< /Title (Chapter) /Parent 6 0 R /Prev 7 0 R /Next 13 0 R /First 10 0 R /Last 12 0 R /Count 3 >>",
                    "<< /Title (A) /Parent 9 0 R /Next 12 0 R /First 11 0 R /Last 11 0 R /Count 1 "
                    "/Dest [3 0 R /Fit] >>",
                    "<< /Title (B) /Parent 10 0 R /Dest [5 0 R /Fit] >>",
                    "<< /Title (C) /Parent 9 0 R /Prev 10 0 R /Dest [4 0 R /Fit] >>",
                    "<< /Title (Web) /Parent 6 0 R /Prev 9 0 R /Next 14 0 R "
                    "/A << /S /URI /URI (https://example.org) >> >>",
                    "<< /Title (Part 2) /Parent 6 0 R /Prev 13 0 R /First 15 0 R /Last 15 0 R /Count -1 "
                    "/A << /S /GoTo /D [4 0 R /Fit] >> >>",
                    "<< /Title (Section 2.1) /Parent 14 0 R /Dest [5 0 R /Fit] >>",
            }))));
    ASSERT_EQ(doc.getPageCount(), 3U);
}

/// "Title@page[children] ...", "-" before the children of a closed bookmark
std::string outlineOf(const std::vector<TocEntry>& entries) {
    std::string res;
    for (const auto& e: entries) {
        res += res.empty() ? "" : " ";
        res += e.title;
        if (e.dest.getURI()) {
            res += "<" + *e.dest.getURI() + ">";
        } else if (e.dest.getPdfPage() != npos) {
            res += "@" + std::to_string(e.dest.getPdfPage() + 1);
        }
        if (!e.children.empty()) {
            res += std::string(e.dest.getExpand() ? "" : "-") + "[" + outlineOf(e.children) + "]";
        }
    }
    return res;
}

std::string outlineIn(const fs::path& path) {
    Notebook out;
    EXPECT_TRUE(out.doc.readPdf(path, true, false)) << path;
    return outlineOf(out.doc.getContents());
}

const std::vector<PdfExportBackend> BACKENDS = {PdfExportBackend::CAIRO,
#ifdef ENABLE_QPDF
                                                PdfExportBackend::QPDF
#endif
};
}  // namespace

TEST(PdfOutline, aBookmarkOfADeletedPageLeavesItsChildren) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        TempDir tmp;
        Notebook n;
        Document& doc = n.doc;
        openPdfWithBookmarks(doc);
        doc.deletePage(xoj::test::writeTo(doc), 0);
        const auto out = tmp.dir / "out.pdf";
        exportTo(doc, out, nullptr, nullptr, false, backend);
        EXPECT_EQ(outlineIn(out), "Section 1.1@1 Chapter[B@2 C@1] Web<https://example.org> Part 2@1-[Section 2.1@2]");
    }
}

TEST(PdfOutline, anExportOfSomePagesLeadsToItsOwnPages) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        TempDir tmp;
        Notebook n;
        Document& doc = n.doc;
        openPdfWithBookmarks(doc);
        const auto out = tmp.dir / "out.pdf";
        exportTo(doc, out, "2-3", nullptr, false, backend);
        EXPECT_EQ(outlineIn(out), "Section 1.1@1 Chapter[B@2 C@1] Web<https://example.org> Part 2@1-[Section 2.1@2]");
    }
}

TEST(PdfOutline, layerByLayerLeadsToTheFirstPageOfAPage) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        TempDir tmp;
        Notebook n;
        Document& doc = n.doc;
        openPdfWithBookmarks(doc);
        addLayerTo(*doc.getPage(0));
        addLayerTo(*doc.getPage(0));
        const auto out = tmp.dir / "out.pdf";
        exportTo(doc, out, nullptr, nullptr, true, backend);
        EXPECT_EQ(outlineIn(out),
                  "Part 1@1[Section 1.1@4] Chapter[A@1[B@5] C@4] Web<https://example.org> Part 2@4-[Section 2.1@5]");
    }
}

TEST(PdfOutline, aHiddenBackgroundKeepsItsBookmarks) {
    for (const auto backend: BACKENDS) {
        SCOPED_TRACE(static_cast<int>(backend));
        TempDir tmp;
        Notebook n;
        Document& doc = n.doc;
        openPdfWithBookmarks(doc);
        const PageRef page = doc.getPage(0);
        page->setLayerVisible(xoj::test::writeTo(*page), 0, false);
        const auto out = tmp.dir / "out.pdf";
        exportTo(doc, out, nullptr, nullptr, false, backend);
        EXPECT_EQ(outlineIn(out),
                  "Part 1@1[Section 1.1@2] Chapter[A@1[B@3] C@2] Web<https://example.org> Part 2@2-[Section 2.1@3]");
    }
}
