/*
 * Xournal++
 *
 * Tests for finding the page which shows a PDF page, after the backgrounds have changed
 *
 * @license GNU GPLv2 or later
 */

#include <memory>

#include <gtest/gtest.h>

#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "model/PageType.h"
#include "model/XojPage.h"
#include "util/Util.h"  // for npos

#include "DocumentEdit.h"

namespace {

PageRef pdfPage(size_t pdfPageNr) {
    auto page = std::make_shared<XojPage>(100, 100);
    page->setBackgroundPdfPageNr(xoj::test::writeTo(*page), pdfPageNr);
    return page;
}

TEST(DocumentPdfIndexTest, followsAPageWhoseBackgroundChanges) {
    DocumentHandler handler;
    Document doc(&handler);
    const PageRef first = pdfPage(0);
    const PageRef second = pdfPage(1);
    doc.addPage(xoj::test::writeTo(doc), first);
    doc.addPage(xoj::test::writeTo(doc), second);
    ASSERT_EQ(doc.findPdfPage(1), 1U);

    // To a plain page, as "page type" and its undo do
    second->setBackgroundType(xoj::test::writeTo(*second), PageType(PageTypeFormat::Plain));
    EXPECT_EQ(doc.findPdfPage(1), npos);

    // Back
    second->setBackgroundType(xoj::test::writeTo(*second), PageType(PageTypeFormat::Pdf));
    second->setBackgroundPdfPageNr(xoj::test::writeTo(*second), 1);
    EXPECT_EQ(doc.findPdfPage(1), 1U);

    // To another PDF page
    second->setBackgroundPdfPageNr(xoj::test::writeTo(*second), 4);
    EXPECT_EQ(doc.findPdfPage(1), npos);
    EXPECT_EQ(doc.findPdfPage(4), 1U);

    // The first of the pages which show it
    first->setBackgroundPdfPageNr(xoj::test::writeTo(*first), 4);
    EXPECT_EQ(doc.findPdfPage(4), 0U);
    EXPECT_EQ(doc.findPdfPage(0), npos);
}

}  // namespace
