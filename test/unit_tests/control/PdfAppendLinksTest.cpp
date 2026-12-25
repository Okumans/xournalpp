/*
 * Xournal++
 *
 * Links of the pages appended to a PDF (PdfDocumentEditor::appendPagesFromFile) keep leading into those pages
 *
 * @license GNU GPLv2 or later
 */

#include "config-features.h"

#ifdef ENABLE_QPDF

#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <glib.h>
#include <gtest/gtest.h>
#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11
#define POINTERHOLDER_TRANSITION 4
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include "../pdf/PdfFromObjects.h"
#include "pdf/base/PdfDocumentEditor.h"

#include "filesystem.h"

using xoj::pdf::PdfBytes;
using xoj::pdf::PdfDocumentEditor;
using xoj::test::pdfFromObjects;

namespace {

std::string link(const std::string& target) {
    return "<< /Type /Annot /Subtype /Link /Rect [10 10 40 40] /Border [0 0 0] " + target + " >>";
}

/// Three pages, which name their targets as old PDFs (/Dests in the catalog) and new ones (name tree) do
PdfBytes source() {
    return pdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /Dests << /old [4 0 R /Fit] /third [5 0 R /Fit] >>"
            " /Names << /Dests 6 0 R >> >>",
            "<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 /MediaBox [0 0 200 200] >>",
            "<< /Type /Page /Parent 2 0 R /Annots [7 0 R 8 0 R 9 0 R 10 0 R 11 0 R 12 0 R] >>",
            "<< /Type /Page /Parent 2 0 R /Annots [13 0 R 14 0 R] >>",
            "<< /Type /Page /Parent 2 0 R >>",
            "<< /Names [(dict) << /D [3 0 R /Fit] >> (next) [4 0 R /Fit] (third) [5 0 R /Fit]] >>",
            link("/Dest /old"),
            link("/A << /S /GoTo /D (next) >>"),
            link("/Dest (third)"),
            link("/A << /S /GoTo /D [5 0 R /Fit] >>"),
            link("/Dest /third"),
            link("/A << /S /URI /URI (https://example.invalid/) >>"),
            link("/Dest (dict)"),                    // back
            link("/A << /S /GoTo /D (nowhere) >>"),  // a name the file does not have
    });
}

/// One page which has the same names, for other places
PdfBytes base() {
    return pdfFromObjects({
            "<< /Type /Catalog /Pages 2 0 R /Dests << /old [3 0 R /Fit] >> /Names << /Dests 4 0 R >> >>",
            "<< /Type /Pages /Kids [3 0 R] /Count 1 /MediaBox [0 0 200 200] >>",
            "<< /Type /Page /Parent 2 0 R >>",
            "<< /Names [(next) [3 0 R /Fit] (third) [3 0 R /Fit]] >>",
    });
}

/// Where each link of the page leads: the number of a page, "uri", "nothing" or "by name"
std::vector<std::string> targets(const PdfBytes& bytes, size_t page) {
    QPDF pdf;
    pdf.processMemoryFile("result", bytes->data(), bytes->size());
    const auto pages = QPDFPageDocumentHelper(pdf).getAllPages();
    std::vector<std::string> out;
    for (auto& annotation: QPDFPageObjectHelper(pages.at(page)).getObjectHandle().getKey("/Annots").aitems()) {
        QPDFObjectHandle dest = annotation.getKey("/Dest");
        if (auto action = annotation.getKey("/A"); action.isDictionary()) {
            if (action.getKey("/S").getName() == "/URI") {
                out.emplace_back("uri");
                continue;
            }
            dest = action.getKey("/D");
        }
        if (dest.isNull()) {
            out.emplace_back("nothing");
        } else if (!dest.isArray()) {
            out.emplace_back("by name");
        } else {
            std::string found = "not a page";
            for (size_t n = 0; n < pages.size(); ++n) {
                if (dest.getArrayItem(0).getObjGen() == pages[n].getObjectHandle().getObjGen()) {
                    found = std::to_string(n);
                }
            }
            out.push_back(found);
        }
    }
    return out;
}

class PdfAppendLinks: public ::testing::Test {
protected:
    void SetUp() override {
        gchar* tmp = g_dir_make_tmp("xoj-append-links-XXXXXX", nullptr);
        ASSERT_NE(tmp, nullptr);
        dir = tmp;
        g_free(tmp);
        const PdfBytes bytes = source();
        std::ofstream(dir / "source.pdf", std::ios::binary) << *bytes;
    }
    void TearDown() override {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    PdfBytes append(const PdfBytes& to, const std::vector<size_t>& pages) {
        const auto result = PdfDocumentEditor::appendPagesFromFile(to, dir / "source.pdf", pages);
        EXPECT_TRUE(result) << result.errorMessage;
        return result.bytes;
    }

    fs::path dir;
};

using Targets = std::vector<std::string>;

TEST_F(PdfAppendLinks, namedTargetsLeadIntoTheAppendedPages) {
    const PdfBytes result = append(base(), {0, 1, 2});
    ASSERT_TRUE(result);
    EXPECT_EQ(targets(result, 1), (Targets{"2", "2", "3", "3", "3", "uri"}));
    EXPECT_EQ(targets(result, 2), (Targets{"1", "nothing"}));
}

TEST_F(PdfAppendLinks, linksToAPageWhichWasNotTakenLoseTheirTarget) {
    const PdfBytes result = append(base(), {0, 1});
    ASSERT_TRUE(result);
    EXPECT_EQ(targets(result, 1), (Targets{"2", "2", "nothing", "nothing", "nothing", "uri"}));
    EXPECT_EQ(targets(result, 2), (Targets{"1", "nothing"}));
}

TEST_F(PdfAppendLinks, linksWorkWhenPagesAreTakenOutOfOrderOrTwice) {
    const PdfBytes result = append(PdfBytes(), {1, 0, 0});
    ASSERT_TRUE(result);
    EXPECT_EQ(targets(result, 0), (Targets{"1", "nothing"}));
    for (size_t page: {1U, 2U}) {
        EXPECT_EQ(targets(result, page), (Targets{"0", "0", "nothing", "nothing", "nothing", "uri"}));
    }
}

}  // namespace

#endif
