/*
 * Xournal++
 *
 * Tests for turning and resizing the pages of a PDF (PdfDocumentEditor::transformPages)
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"

#ifdef ENABLE_QPDF

#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFWriter.hh>

#include "model/LinkDestination.h"
#include "model/PageTransform.h"
#include "pdf/base/PdfDocumentEditor.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"

using xoj::PageChange;
using xoj::PageSize;
using xoj::PageTransform;
using xoj::pdf::PdfBytes;
using xoj::pdf::PdfDocumentEditor;
using Point = xoj::util::Point<double>;
using Fit = PageChange::Fit;

namespace {

/// Page 1 shows 200 x 300 points of a larger page. In page coordinates (from the top left corner):
/// a red square at (10, 10) of 40, the word "Hello" with its baseline at (80, 140), and a rectangle at (100, 240) of
/// 80 x 40 with a gradient from green to blue. What the CropBox hides is blue.
/// Page 2 has the same size, and shows a green square at (10, 10) of 40.
PdfBytes makePdf(const std::string& rotate = "") {
    auto stream = [](const std::string& data) {
        return "<< /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
    };
    const std::vector<std::string> objects = {
            "<< /Type /Catalog /Pages 2 0 R /Outlines 10 0 R /AcroForm << /Fields [12 0 R] >> >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 260 380] /CropBox [20 40 220 340] " + rotate +
                    " /Resources << /Font << /F1 5 0 R >> /Pattern << /P1 13 0 R >> >> >>",
            "<< /Type /Page /Parent 2 0 R /Contents [6 0 R 7 0 R] /Annots [8 0 R 12 0 R] >>",
            "<< /Type /Page /Parent 2 0 R /Contents 9 0 R /Annots [14 0 R] >>",
            "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
            // The operators go on in the next stream, and the last one leaves more states than were entered
            stream("0 0 1 rg 0 0 20 380 re f 0 0 260 40 re f 1 0 0 rg 30 290 40 40 re f 0 g BT /F1 20 Tf 100 200"),
            stream("Td (Hello) Tj ET Q Q /Pattern cs /P1 scn 120 60 80 40 re f"),
            "<< /Type /Annot /Subtype /Link /Rect [100 195 160 220] /Border [0 0 0] /Dest [4 0 R /XYZ 50 250 0] >>",
            stream("0 1 0 rg 30 290 40 40 re f"),
            "<< /Type /Outlines /First 11 0 R /Last 11 0 R /Count 1 >>",
            "<< /Title (Hello) /Parent 10 0 R /Dest [3 0 R /XYZ 100 220 0] >>",
            "<< /Type /Annot /Subtype /Widget /FT /Tx /T (name) /Rect [100 100 160 120] /DA (/Helv 12 Tf 0 g) >>",
            "<< /PatternType 2 /Shading << /ShadingType 2 /ColorSpace /DeviceRGB /Coords [120 0 200 0] "
            "/Function << /FunctionType 2 /Domain [0 1] /C0 [0 1 0] /C1 [0 0 1] /N 1 >> >> >>",
            "<< /Type /Annot /Subtype /Link /Rect [30 290 70 330] /Border [0 0 0] "
            "/A << /S /GoTo /D [3 0 R /XYZ 100 220 0] >> >>",
    };
    auto pdf = std::make_shared<std::string>("%PDF-1.7\n");
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(pdf->size());
        *pdf += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const size_t xref = pdf->size();
    const std::string size = std::to_string(objects.size() + 1);
    *pdf += "xref\n0 " + size + "\n0000000000 65535 f \n";
    for (size_t offset: offsets) {
        const std::string digits = std::to_string(offset);
        *pdf += std::string(10 - digits.size(), '0') + digits + " 00000 n \n";
    }
    *pdf += "trailer\n<< /Size " + size + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return pdf;
}

struct Color {
    int r, g, b;
};

class Reader {
public:
    explicit Reader(const PdfBytes& bytes, const std::string& password = "") {
        GError* error = nullptr;
        EXPECT_TRUE(doc.load(bytes, password, &error)) << (error ? error->message : "");
        g_clear_error(&error);
    }
    PageSize size(size_t page) const { return {doc.getPage(page)->getWidth(), doc.getPage(page)->getHeight()}; }
    size_t count() const { return doc.getPageCount(); }

    Color at(size_t page, Point p) const {
        cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
        cairo_t* cr = cairo_create(surface);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_paint(cr);
        cairo_translate(cr, -std::floor(p.x), -std::floor(p.y));
        doc.getPage(page)->render(cr);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        const unsigned char* d = cairo_image_surface_get_data(surface);
        const Color res{d[2], d[1], d[0]};
        cairo_surface_destroy(surface);
        return res;
    }
    XojPdfRectangle text(size_t page) const {
        const auto found = doc.getPage(page)->findText("Hello");
        EXPECT_EQ(found.size(), 1U);
        return found.empty() ? XojPdfRectangle{} : found.front();
    }
    XojPdfPage::Link link(size_t page) const {
        auto links = doc.getPage(page)->getLinks();
        EXPECT_EQ(links.size(), 1U);
        return links.empty() ? XojPdfPage::Link{} : std::move(links.front());
    }

private:
    XojPdfDocument doc;
};

bool isRed(Color c) { return c.r > 200 && c.g < 60 && c.b < 60; }
bool isGreen(Color c) { return c.r < 60 && c.g > 200 && c.b < 60; }
bool isWhite(Color c) { return c.r > 240 && c.g > 240 && c.b > 240; }
bool isMostlyGreen(Color c) { return c.r < 60 && c.g > 150 && c.g > c.b + 50; }
bool isMostlyBlue(Color c) { return c.r < 60 && c.b > 150 && c.b > c.g + 50; }

/// Checks that everything on page 1 is where the transformation takes it from its place on the original page
void expectTransformed(const PdfBytes& original, const PdfBytes& edited, const PageTransform& t, size_t page = 0,
                       const std::string& password = "") {
    const Reader before(original, password);
    const Reader after(edited, password);
    EXPECT_NEAR(after.size(page).width, t.size.width, 1e-3);
    EXPECT_NEAR(after.size(page).height, t.size.height, 1e-3);

    const xoj::util::Rectangle<double> paper(0, 0, t.size.width, t.size.height);
    auto check = [&](const char* what, Point p, const std::function<bool(Color)>& expected) {
        const Point q = t.apply(p);
        if (q.x < 0 || q.y < 0 || q.x >= paper.width || q.y >= paper.height) {
            return;  // Cut off
        }
        const Color c = after.at(page, q);
        EXPECT_TRUE(expected(c)) << what << " at " << q.x << ", " << q.y << ": " << c.r << " " << c.g << " " << c.b;
    };
    check("red square", {15, 15}, isRed);
    check("red square", {45, 45}, isRed);
    check("beside the square", {55, 55}, isWhite);
    check("start of the gradient", {106, 260}, isMostlyGreen);
    check("end of the gradient", {174, 260}, isMostlyBlue);
    // What was hidden stays hidden: left of the page and below it
    check("beside the page", {-10, 150}, isWhite);
    check("below the page", {100, 315}, isWhite);

    const auto expectPlace = [&](const char* what, const XojPdfRectangle& from, const XojPdfRectangle& to) {
        SCOPED_TRACE(what);
        const auto r = t.apply(xoj::util::Rectangle<double>(from.x1, from.y1, from.x2 - from.x1, from.y2 - from.y1));
        EXPECT_NEAR(std::min(to.x1, to.x2), r.x, 0.2);
        EXPECT_NEAR(std::min(to.y1, to.y2), r.y, 0.2);
        EXPECT_NEAR(std::max(to.x1, to.x2), r.x + r.width, 0.2);
        EXPECT_NEAR(std::max(to.y1, to.y2), r.y + r.height, 0.2);
    };
    if (t.degreesCW == 0) {  // Poppler finds text on turned pages in other coordinates
        const auto text = before.text(0);
        if (const auto end = t.apply(Point{text.x2, text.y2}); end.x < paper.width && end.y < paper.height) {
            expectPlace("text", text, after.text(page));  // It was not cut off
        }
    }
    expectPlace("link", before.link(0).bounds, after.link(page).bounds);
}

PageTransform resizing(PageSize size, Fit fit, Point anchor = {0, 0}, int degrees = 0) {
    PageChange change;
    change.size = size;
    change.fit = fit;
    change.anchor = anchor;
    change.degreesCW = degrees;
    return change.forPage({200, 300});
}

PdfBytes transformed(const PdfBytes& base, const PageTransform& t, size_t page = 0) {
    auto res = PdfDocumentEditor::transformPages(base, {{page, t, false}});
    EXPECT_TRUE(res) << res.errorMessage;
    EXPECT_EQ(res.pages, (std::vector<size_t>{page}));
    return res.bytes;
}

/// Where the bookmark of page 1 leads to, from the top left corner
Point bookmarkTarget(const PdfBytes& bytes) {
    const auto link = Reader(bytes).link(1);  // It has the same destination
    const auto dest = link.action->getDestination();
    EXPECT_EQ(dest->getPdfPage(), 0U);
    return {dest->getLeft(), dest->getTop()};
}
}  // namespace

TEST(PageTransformPdf, TheTestPageIsWhatItSays) {
    const auto pdf = makePdf();
    expectTransformed(pdf, pdf, PageTransform::turning({200, 300}, 0));
}

TEST(PageTransformPdf, MovesAndScalesEverythingWithTheContent) {
    const auto pdf = makePdf();
    for (const auto& t:
         {resizing({300, 400}, Fit::KEEP), resizing({300, 400}, Fit::KEEP, {1, 1}),
          resizing({300, 400}, Fit::KEEP, {0.5, 0}), resizing({150, 250}, Fit::KEEP, {0.5, 0.5}),
          resizing({400, 600}, Fit::SCALE), resizing({100, 150}, Fit::SCALE), resizing({500, 330}, Fit::SCALE),
          PageTransform::turning({200, 300}, 90), resizing({500, 330}, Fit::KEEP, {1, 0}, 90),
          resizing({500, 330}, Fit::SCALE, {}, 180), resizing({500, 330}, Fit::SCALE, {}, 270)}) {
        SCOPED_TRACE("turned by " + std::to_string(t.degreesCW) + ", scaled by " + std::to_string(t.scale) + ", to " +
                     std::to_string(t.size.width) + " x " + std::to_string(t.size.height));
        const auto edited = transformed(pdf, t);
        expectTransformed(pdf, edited, t);
        // The other page is as it was
        EXPECT_EQ(Reader(edited).size(1), (PageSize{200, 300}));
        EXPECT_TRUE(isGreen(Reader(edited).at(1, {30, 30})));
    }
}

TEST(PageTransformPdf, WorksOnTurnedPages) {
    for (int rotation: {90, 180, 270}) {
        const auto pdf = makePdf("/Rotate " + std::to_string(rotation));
        // The page as it is shown
        const auto shown = PageTransform::turning({200, 300}, rotation);
        for (const auto& [fit, scale]: {std::pair{Fit::KEEP, 1.0}, {Fit::SCALE, 2.0}}) {
            SCOPED_TRACE("page turned by " + std::to_string(rotation) + ", scaled by " + std::to_string(scale));
            PageChange change;
            change.fit = fit;
            change.anchor = {1, 0};
            change.size = PageSize{shown.size.width * 2, shown.size.height * scale + (scale == 1.0 ? 50 : 0)};
            const auto t = change.forPage(shown.size);
            const auto edited = transformed(pdf, t);

            const Reader reader(edited);
            EXPECT_NEAR(reader.size(0).width, t.size.width, 1e-3);
            EXPECT_NEAR(reader.size(0).height, t.size.height, 1e-3);
            EXPECT_TRUE(isRed(reader.at(0, t.apply(shown.apply(Point{20, 20})))));
            EXPECT_TRUE(isWhite(reader.at(0, t.apply(shown.apply(Point{60, 60})))));
            EXPECT_TRUE(isMostlyGreen(reader.at(0, t.apply(shown.apply(Point{106, 260})))));
        }
    }
}

TEST(PageTransformPdf, LinksAndBookmarksLeadToTheSamePlace) {
    const auto pdf = makePdf();
    // On the page, the target is 100 - 20 from the left and 340 - 220 from the top
    for (const auto& t: {resizing({300, 420}, Fit::KEEP, {1, 1}), resizing({400, 600}, Fit::SCALE),
                         resizing({300, 300}, Fit::KEEP, {1, 0})}) {
        const auto once = transformed(pdf, t);
        const Point expected = t.apply(Point{80, 120});
        EXPECT_NEAR(bookmarkTarget(once).x, expected.x, 0.01);
        EXPECT_NEAR(bookmarkTarget(once).y, expected.y, 0.01);
    }
}

TEST(PageTransformPdf, WhatWasCutOffComesBack) {
    const auto pdf = makePdf();
    const auto cut = transformed(pdf, resizing({60, 60}, Fit::KEEP));
    EXPECT_TRUE(isRed(Reader(cut).at(0, {20, 20})));

    PageChange back;
    back.size = PageSize{200, 300};
    const auto whole = transformed(cut, back.forPage({60, 60}));
    expectTransformed(pdf, whole, PageTransform::turning({200, 300}, 0));

    // The same after scaling in between. The hidden parts of the original page never appear.
    PageChange half;
    half.factor = 0.5;
    half.fit = Fit::SCALE;
    const auto small = transformed(cut, half.forPage({60, 60}));
    PageChange larger;
    larger.size = PageSize{130, 180};
    larger.anchor = {1, 0};
    const auto end = transformed(small, larger.forPage({30, 30}));
    expectTransformed(pdf, end, PageTransform{0, 0.5, {100, 0}, {130, 180}});
}

TEST(PageTransformPdf, APageShownElsewhereStaysAndSharesItsContent) {
    // Something that cannot be compressed away
    std::string noise = "% ";
    unsigned v = 1;
    for (int i = 0; i < 200000; ++i) {
        v = v * 1103515245U + 12345U;
        noise += static_cast<char>('!' + (v >> 16U) % 90);
    }
    auto withNoise = [&noise] {
        const auto small = makePdf();
        QPDF pdf;
        pdf.processMemoryFile("test", small->data(), small->size());
        auto page = pdf.getAllPages()[0];
        page.addPageContents(QPDFObjectHandle::newStream(&pdf, noise + "\n"), true);
        QPDFWriter writer(pdf);
        writer.setOutputMemory();
        writer.write();
        const auto buffer = writer.getBufferSharedPointer();
        return std::make_shared<const std::string>(reinterpret_cast<const char*>(buffer->getBuffer()),
                                                   buffer->getSize());
    };
    const PdfBytes pdf = withNoise();
    ASSERT_GT(pdf->size(), 100000U);

    const auto larger = resizing({400, 600}, Fit::SCALE);
    const auto margin = resizing({260, 300}, Fit::KEEP, {1, 0});
    const auto res = PdfDocumentEditor::transformPages(pdf, {{0, larger, true}, {0, margin, false}});
    ASSERT_TRUE(res) << res.errorMessage;
    EXPECT_EQ(res.pages, (std::vector<size_t>{2, 0}));
    EXPECT_EQ(Reader(res.bytes).count(), 3U);
    expectTransformed(pdf, res.bytes, larger, 2);
    expectTransformed(pdf, res.bytes, margin, 0);
    EXPECT_LT(res.bytes->size(), pdf->size() + 5000);

    // A page that was only turned has its content in common, too
    const auto turned = PdfDocumentEditor::transformPages(pdf, {{0, PageTransform::turning({200, 300}, 180), true}});
    ASSERT_TRUE(turned);
    const auto both = PdfDocumentEditor::transformPages(turned.bytes, {{0, margin, false}});
    ASSERT_TRUE(both);
    expectTransformed(pdf, both.bytes, margin, 0);
    expectTransformed(pdf, both.bytes, PageTransform::turning({200, 300}, 180), 2);
    EXPECT_LT(both.bytes->size(), pdf->size() + 5000);
}

TEST(PageTransformPdf, FormFieldsAndOtherBoxesFollow) {
    const auto edited = transformed(makePdf(), resizing({400, 600}, Fit::SCALE));
    QPDF pdf;
    pdf.processMemoryFile("test", edited->data(), edited->size());
    auto page = pdf.getAllPages()[0];
    EXPECT_FALSE(page.hasKey("/CropBox"));
    auto field = pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0);
    // Twice (100 - 20, 100 - 40, ...)
    const std::array<double, 4> expected{160, 120, 280, 160};
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(field.getKey("/Rect").getArrayItem(i).getNumericValue(), expected[static_cast<size_t>(i)], 1e-6);
    }
    EXPECT_EQ(field.getKey("/DA").getStringValue(), "/Helv 24 Tf 0 g");

    // A copy has fields of its own
    const auto copied = PdfDocumentEditor::transformPages(makePdf(), {{0, resizing({400, 600}, Fit::SCALE), true}});
    ASSERT_TRUE(copied);
    QPDF two;
    two.processMemoryFile("test", copied.bytes->data(), copied.bytes->size());
    auto original = two.getAllPages()[0];
    auto rect = original.getKey("/Annots").getArrayItem(1).getKey("/Rect");
    EXPECT_NEAR(rect.getArrayItem(0).getNumericValue(), 100, 1e-6);
    EXPECT_EQ(two.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayNItems(), 2);
}

TEST(PageTransformPdf, WorksOnEncryptedFiles) {
    const auto plain = makePdf();
    QPDF pdf;
    pdf.processMemoryFile("test", plain->data(), plain->size());
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.setR6EncryptionParameters("secret", "owner", true, true, true, true, true, true, qpdf_r3p_full, true);
    writer.write();
    const auto buffer = writer.getBufferSharedPointer();
    const PdfBytes encrypted =
            std::make_shared<const std::string>(reinterpret_cast<const char*>(buffer->getBuffer()), buffer->getSize());

    const auto t = resizing({400, 700}, Fit::SCALE);
    EXPECT_FALSE(PdfDocumentEditor::transformPages(encrypted, {{0, t, false}}, "wrong"));
    const auto res = PdfDocumentEditor::transformPages(encrypted, {{0, t, false}}, "secret");
    ASSERT_TRUE(res) << res.errorMessage;
    expectTransformed(encrypted, res.bytes, t, 0, "secret");
    // Not with poppler: 24.02 (Ubuntu 24.04) crashes on a wrong password
    QPDF locked;
    locked.setSuppressWarnings(true);
    EXPECT_THROW(locked.processMemoryFile("test", res.bytes->data(), res.bytes->size(), "wrong"), QPDFExc)
            << "still encrypted";
}

TEST(PageTransformPdf, AnEmptyPageGetsItsSize) {
    QPDF pdf;
    pdf.emptyPDF();
    pdf.addPage(QPDFObjectHandle::parse(&pdf, "<< /Type /Page /MediaBox [0 0 200 300] >>"), false);
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.write();
    const auto buffer = writer.getBufferSharedPointer();
    const PdfBytes empty =
            std::make_shared<const std::string>(reinterpret_cast<const char*>(buffer->getBuffer()), buffer->getSize());
    EXPECT_EQ(Reader(transformed(empty, resizing({400, 500}, Fit::SCALE))).size(0), (PageSize{400, 500}));
}

#endif
