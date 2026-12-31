/*
 * Xournal++
 *
 * Tests for xoj::drawWithPdf(): what is locked while the PDF is rendered, and what happens if the page changes
 * meanwhile
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>

#include "control/PdfCache.h"
#include "control/PdfPageDrawing.h"
#include "control/settings/Settings.h"
#include "model/Document.h"
#include "model/DocumentHandler.h"
#include "pdf/base/XojPdfDocument.h"
#include "util/raii/CairoWrappers.h"
#include "view/PdfPart.h"

#include "PdfLibraryHold.h"
#include "filesystem.h"

namespace {
constexpr double SIZE = 100;

XojPdfDocument somePdf(int pages) {
    auto data = std::make_unique<std::string>();
    {
        const xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create_for_stream(
                                                          [](void* out, const unsigned char* bytes, unsigned int n) {
                                                              static_cast<std::string*>(out)->append(
                                                                      reinterpret_cast<const char*>(bytes), n);
                                                              return CAIRO_STATUS_SUCCESS;
                                                          },
                                                          data.get(), SIZE, SIZE),
                                                  xoj::util::adopt);
        const xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        for (int i = 0; i < pages; ++i) {
            cairo_rectangle(cr.get(), 10, 10, 50, 50);
            cairo_fill(cr.get());
            cairo_show_page(cr.get());
        }
        cairo_surface_finish(surface.get());
    }
    XojPdfDocument doc;
    EXPECT_TRUE(doc.load(std::move(data), "", nullptr));
    return doc;
}

xoj::view::PdfPartRequest wholePage(size_t pdfPage) { return {pdfPage, 1.0, Range(0, 0, SIZE, SIZE), SIZE, SIZE}; }

class PdfPageDrawingTest: public ::testing::Test {
protected:
    /// Whether another thread could edit now
    bool isUnlocked() {
        return std::async(std::launch::async, [this] { return std::unique_lock(doc, std::try_to_lock).owns_lock(); })
                .get();
    }

    DocumentHandler handler;
    Document doc{&handler};
    XojPdfDocument pdf = somePdf(5);
    Settings settings{fs::temp_directory_path() / "xopp-pdf-page-drawing.xml"};
    std::shared_ptr<PdfCache> cache = std::make_shared<PdfCache>(pdf, &settings);
    xoj::view::PdfPart part;
    int looks = 0;
    int draws = 0;
};

TEST_F(PdfPageDrawingTest, theDocumentIsFreeDuringTheRenderAndLockedForTheDrawing) {
    xoj::test::PdfLibraryHold library(pdf.getPage(1));
    std::promise<void> looked;
    auto drawing = std::async(std::launch::async, [&] {
        return xoj::drawWithPdf(
                doc, cache, part,
                [&] {
                    if (++looks == 1) {
                        looked.set_value();
                    }
                    return wholePage(0);
                },
                [&] {
                    ++draws;
                    EXPECT_FALSE(isUnlocked());
                });
    });
    looked.get_future().wait();
    {
        const std::unique_lock edit(doc);
        EXPECT_TRUE(library.isHeld()) << "the edit has waited for the render";
    }
    library.release();
    EXPECT_TRUE(drawing.get());
    EXPECT_EQ(looks, 2);
    EXPECT_EQ(draws, 1);
}

TEST_F(PdfPageDrawingTest, whatNeedsNoRenderIsDrawnAtTheFirstLook) {
    const auto draw = [this](std::optional<xoj::view::PdfPartRequest> request) {
        looks = 0;
        draws = 0;
        EXPECT_TRUE(xoj::drawWithPdf(
                doc, cache, part,
                [&] {
                    ++looks;
                    return request;
                },
                [&] { ++draws; }));
        EXPECT_EQ(draws, 1);
    };
    draw(wholePage(0));
    EXPECT_EQ(looks, 2);

    xoj::test::PdfLibraryHold library(pdf.getPage(1));
    draw(std::nullopt);
    EXPECT_EQ(looks, 1) << "no PDF";
    draw(wholePage(0));
    EXPECT_EQ(looks, 1) << "the part from before";
    part = {};
    draw(wholePage(0));
    EXPECT_EQ(looks, 1) << "from the cache";
    EXPECT_TRUE(library.isHeld());
}

TEST_F(PdfPageDrawingTest, aPageWhichChangesDuringTheRenderIsDrawnWithItsNewPdfPage) {
    size_t pdfPage = 0;
    size_t drawn = 0;
    EXPECT_TRUE(xoj::drawWithPdf(
            doc, cache, part, [&] { return wholePage(++looks == 1 ? pdfPage++ : pdfPage); }, [&] { drawn = pdfPage; }));
    EXPECT_EQ(drawn, 1U);
    EXPECT_TRUE(part.fits(wholePage(1)));
}

TEST_F(PdfPageDrawingTest, nothingIsDrawnIfThePageChangesAgainAndAgain) {
    EXPECT_FALSE(xoj::drawWithPdf(
            doc, cache, part, [&] { return wholePage(static_cast<size_t>(looks++)); }, [&] { ++draws; }));
    EXPECT_EQ(draws, 0) << "white paper, or the wrong page";
}

TEST_F(PdfPageDrawingTest, withoutACacheThePageIsSaidToBeMissing) {
    EXPECT_TRUE(xoj::drawWithPdf(doc, nullptr, part, [&] { return wholePage(0); }, [&] { ++draws; }));
    EXPECT_EQ(draws, 1);
}

}  // namespace
