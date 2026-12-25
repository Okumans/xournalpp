/*
 * Xournal++
 *
 * Tests for where the links and bookmarks of a PDF lead on the page as it is shown
 *
 * @license GNU GPLv2 or later
 */

#include <memory>
#include <string>
#include <vector>

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/LinkDestination.h"
#include "pdf/base/XojPdfAction.h"
#include "pdf/base/XojPdfBookmarkIterator.h"
#include "pdf/base/XojPdfDocument.h"
#include "pdf/base/XojPdfPage.h"

#include "PdfFromObjects.h"
#include "config-features.h"  // for ENABLE_QPDF

using xoj::test::pdfFromObjects;
using xoj::test::pdfStream;

namespace {

/// Page 1 has a red square around the point (60, 240) of its user space, in a CropBox which does not start at the
/// origin. A link on page 2 and a bookmark lead to that point.
xoj::pdf::PdfBytes makePdf(int rotate, const std::string& xyz = "60 240 0") {
    const std::string dest = "[3 0 R /XYZ " + xyz + "]";
    return pdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /Outlines 7 0 R >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 260 380] /Rotate " + std::to_string(rotate) +
                    " >>",
            // /Rotate is inherited from the page tree, the CropBox is the page's own
            "<< /Type /Page /Parent 2 0 R /CropBox [20 40 220 340] /Contents 5 0 R >>",
            "<< /Type /Page /Parent 2 0 R /Annots [6 0 R] >>",
            pdfStream("1 0 0 rg 54 234 12 12 re f"),
            "<< /Type /Annot /Subtype /Link /Rect [100 195 160 220] /Border [0 0 0] /Dest " + dest + " >>",
            "<< /Type /Outlines /First 8 0 R /Last 8 0 R /Count 1 >>",
            "<< /Title (Square) /Parent 7 0 R /Dest " + dest + " >>",
    });
}

void load(XojPdfDocument& doc, const xoj::pdf::PdfBytes& bytes) {
    GError* error = nullptr;
    ASSERT_TRUE(doc.load(bytes, "", &error)) << (error ? error->message : "");
}

LinkDestination linkDestination(const XojPdfDocument& doc) {
    auto links = doc.getPage(1)->getLinks();
    EXPECT_EQ(links.size(), 1U);
    return links.empty() ? LinkDestination() : *links.front().action->getDestination();
}

LinkDestination bookmarkDestination(const XojPdfDocument& doc) {
    std::unique_ptr<XojPdfBookmarkIterator> iter(doc.getContentsIter());
    if (!iter) {
        ADD_FAILURE() << "no bookmarks";
        return {};
    }
    std::unique_ptr<XojPdfAction> action(iter->getAction());
    return *action->getDestination();
}

bool isRed(const XojPdfDocument& doc, double x, double y) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1, 1);
    cairo_t* cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    cairo_translate(cr, -x + 0.5, -y + 0.5);
    doc.getPage(0)->render(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    const unsigned char* d = cairo_image_surface_get_data(surface);
    const bool res = d[2] > 200 && d[1] < 60 && d[0] < 60;
    cairo_surface_destroy(surface);
    return res;
}

struct Turn {
    int rotate;
    double x, y;  ///< Where the point is on the shown page, from its top left corner
};

class LinkDestinationTest: public testing::TestWithParam<Turn> {};

TEST_P(LinkDestinationTest, leadsToThePointOfTheShownPage) {
    const Turn turn = GetParam();
#ifndef ENABLE_QPDF
    if (turn.rotate != 0) {
        GTEST_SKIP() << "Poppler does not tell the rotation of a page";
    }
#endif
    XojPdfDocument doc;
    load(doc, makePdf(turn.rotate));
    ASSERT_TRUE(isRed(doc, turn.x, turn.y)) << "the test expects the wrong place";

    for (const LinkDestination& dest: {linkDestination(doc), bookmarkDestination(doc)}) {
        EXPECT_EQ(dest.getPdfPage(), 0U);
        ASSERT_TRUE(dest.shouldChangeLeft());
        ASSERT_TRUE(dest.shouldChangeTop());
        EXPECT_NEAR(dest.getLeft(), turn.x, 0.01);
        EXPECT_NEAR(dest.getTop(), turn.y, 0.01);
    }
}

INSTANTIATE_TEST_SUITE_P(Rotations, LinkDestinationTest,
                         testing::Values(Turn{0, 40, 100}, Turn{90, 200, 40}, Turn{180, 160, 200}, Turn{270, 100, 160}),
                         [](const auto& info) { return "rotate" + std::to_string(info.param.rotate); });

TEST(LinkDestinationCoordinatesTest, aCoordinateLeftOpenStaysOpenOnTheAxisItBecomes) {
#ifndef ENABLE_QPDF
    GTEST_SKIP() << "Poppler does not tell the rotation of a page";
#endif
    XojPdfDocument doc;
    load(doc, makePdf(90, "null 240 null"));
    const LinkDestination dest = linkDestination(doc);
    // The height on the unturned page runs across the turned one
    ASSERT_TRUE(dest.shouldChangeLeft());
    EXPECT_NEAR(dest.getLeft(), 200, 0.01);
    EXPECT_FALSE(dest.shouldChangeTop());
}

TEST(LinkDestinationCoordinatesTest, aCoordinateLeftOpenStaysOpenWhereTheCropBoxHasAnOrigin) {
    XojPdfDocument doc;
    load(doc, makePdf(0, "null null null"));
    const LinkDestination dest = linkDestination(doc);
    EXPECT_FALSE(dest.shouldChangeLeft());
    EXPECT_FALSE(dest.shouldChangeTop());
}

TEST(LinkDestinationCoordinatesTest, aPointOutsideTheCropBoxLandsOnTheEdgeOfThePage) {
    XojPdfDocument doc;
    load(doc, makePdf(0, "10 360 0"));
    const LinkDestination dest = linkDestination(doc);
    ASSERT_TRUE(dest.shouldChangeLeft());
    EXPECT_NEAR(dest.getLeft(), 0, 0.01);
    ASSERT_TRUE(dest.shouldChangeTop());
    EXPECT_NEAR(dest.getTop(), 0, 0.01);
}

}  // namespace
