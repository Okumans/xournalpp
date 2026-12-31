/*
 * Xournal++
 *
 * Tests for xoj::drawWithPdf(): what is locked while the PDF is rendered, and what happens if the page changes
 * meanwhile
 *
 * @license GNU GPLv2 or later
 */

#include <chrono>
#include <cstdint>
#include <functional>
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
#include "model/DocumentWrite.h"
#include "pdf/base/XojPdfDocument.h"
#include "util/raii/CairoWrappers.h"
#include "view/PdfPart.h"

#include "PdfLibraryHold.h"
#include "filesystem.h"

namespace {
constexpr double SIZE = 100;

std::unique_ptr<std::string> somePdf(int pages) {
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
    return data;
}

xoj::view::PdfPartRequest wholePage(size_t pdfPage) { return {pdfPage, 1.0, Range(0, 0, SIZE, SIZE), SIZE, SIZE}; }

class PdfPageDrawingTest: public ::testing::Test {
protected:
    PdfPageDrawingTest() {
        EXPECT_TRUE(doc.readPdf(DocumentWrite(doc), {}, false, true, somePdf(5)));
        pdf = doc.getPdfDocument();
        cache = std::make_shared<PdfCache>(pdf, &settings);
    }
    /// The page of somePdf() is black there, and what is said of a missing page is not
    bool isThePageSeen() const {
        const xoj::util::CairoSurfaceSPtr surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 100, 100),
                                                  xoj::util::adopt);
        const xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
        part.paintTo(cr.get(), SIZE, SIZE);
        cairo_surface_flush(surface.get());
        const auto* row =
                cairo_image_surface_get_data(surface.get()) + 15 * cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(row)[15] == 0xff000000U;
    }
    /// Whether another thread could edit now
    bool isUnlocked() {
        return std::async(std::launch::async, [this] { return std::unique_lock(doc, std::try_to_lock).owns_lock(); })
                .get();
    }

    DocumentHandler handler;
    Document doc{&handler};
    XojPdfDocument pdf;
    Settings settings{fs::temp_directory_path() / "xopp-pdf-page-drawing.xml"};
    std::shared_ptr<PdfCache> cache;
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

TEST_F(PdfPageDrawingTest, withoutAPdfThePageIsSaidToBeMissing) {
    doc.resetPdf();
    EXPECT_TRUE(xoj::drawWithPdf(doc, nullptr, part, [&] { return wholePage(0); }, [&] { ++draws; }));
    EXPECT_EQ(draws, 1);
    EXPECT_FALSE(isThePageSeen());
}

/// An edit has given the document another PDF, and a job draws before the cache is told
TEST_F(PdfPageDrawingTest, aPageOfAPdfTheCacheDoesNotKnowYetIsNotMissing) {
    EXPECT_TRUE(xoj::drawWithPdf(doc, cache, part, [&] { return wholePage(0); }, [&] { ++draws; }));
    {
        const DocumentWrite edit(doc);
        ASSERT_TRUE(doc.replacePdfBytes(somePdf(7), {}, true));
    }
    EXPECT_TRUE(xoj::drawWithPdf(doc, cache, part, [&] { return wholePage(6); }, [&] { ++draws; }));
    EXPECT_EQ(draws, 2);
    EXPECT_TRUE(isThePageSeen());

    // The cache has the new PDF now, and keeps what it has rendered of it when it is told
    EXPECT_FALSE(cache->setDocument(doc.getPdfDocument()));
    EXPECT_TRUE(cache->findPart(wholePage(6)).fits(wholePage(6)));
    EXPECT_FALSE(cache->findPart(wholePage(0)).fits(wholePage(0))) << "of the old PDF";
}

/// It is replaced during the render
TEST_F(PdfPageDrawingTest, aPictureOfTheOldPdfIsNotTakenForThePageOfTheNewOne) {
    int renders = 0;
    EXPECT_TRUE(xoj::drawWithPdf(
            doc, cache, part, [&] { return wholePage(4); }, [&] { ++draws; },
            [&](const std::function<void()>& render) {
                render();
                if (++renders == 1) {
                    const DocumentWrite edit(doc);
                    EXPECT_TRUE(doc.replacePdfBytes(somePdf(7), {}, true));
                }
                return true;
            }));
    EXPECT_EQ(renders, 2);
    EXPECT_EQ(draws, 1);
}

/// As after every edit of the PDF: documentChanged() tells the cache at once, long before the render is done
TEST_F(PdfPageDrawingTest, aPictureOfTheOldPdfIsNotUsedIfTheCacheWasToldDuringTheRender) {
    int renders = 0;
    EXPECT_TRUE(xoj::drawWithPdf(
            doc, cache, part, [&] { return wholePage(4); }, [&] { ++draws; },
            [&](const std::function<void()>& render) {
                render();
                if (++renders == 1) {
                    {
                        const DocumentWrite edit(doc);
                        EXPECT_TRUE(doc.replacePdfBytes(somePdf(7), {}, true));
                    }
                    EXPECT_TRUE(cache->setDocument(doc.getPdfDocument()));
                }
                return true;
            }));
    EXPECT_EQ(renders, 2) << "the picture of the old PDF was drawn";
    EXPECT_EQ(draws, 1);
}

/// Its first PDF: the view has no cache yet
TEST_F(PdfPageDrawingTest, thePagesOfAFirstPdfAreSeenWithoutACache) {
    EXPECT_TRUE(xoj::drawWithPdf(doc, nullptr, part, [&] { return wholePage(2); }, [&] { ++draws; }));
    EXPECT_EQ(draws, 1);
    EXPECT_TRUE(isThePageSeen());
}

}  // namespace
