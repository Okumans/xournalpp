/*
 * Xournal++
 *
 * What is drawn for a page of a PDF
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <memory>

#include <cairo.h>
#include <gtest/gtest.h>

#include "model/PageRef.h"
#include "model/XojPage.h"
#include "util/raii/CairoWrappers.h"
#include "view/DocumentView.h"
#include "view/PdfPart.h"

namespace {
constexpr int WIDTH = 595;
constexpr int HEIGHT = 842;

struct Paper {
    Paper():
            surface(cairo_image_surface_create(CAIRO_FORMAT_ARGB32, WIDTH, HEIGHT), xoj::util::adopt),
            cr(cairo_create(surface.get()), xoj::util::adopt) {
        cairo_set_source_rgb(cr.get(), 1, 1, 1);
        cairo_paint(cr.get());
    }
    uint32_t at(int x, int y) const {
        cairo_surface_flush(surface.get());
        const auto* data = cairo_image_surface_get_data(surface.get());
        const int stride = cairo_image_surface_get_stride(surface.get());
        return reinterpret_cast<const uint32_t*>(data + y * stride)[x] & 0xffffffU;
    }
    int count(uint32_t colour) const {
        int n = 0;
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                n += at(x, y) == colour ? 1 : 0;
            }
        }
        return n;
    }

    xoj::util::CairoSurfaceSPtr surface;
    xoj::util::CairoSPtr cr;
};

constexpr uint32_t WHITE = 0xffffff;
constexpr uint32_t BLACK = 0x000000;
constexpr uint32_t GREY = 0xcccccc;

PageRef pdfPage() { return std::make_shared<XojPage>(WIDTH, HEIGHT, PageBackground::ofPdfPage(7)); }
}  // namespace

TEST(PdfPart, aMissingPageIsSaid) {
    Paper paper;
    const xoj::view::PdfPart missing;
    DocumentView().drawPage(pdfPage(), paper.cr.get(), true, xoj::view::backgroundWithPdf(missing));
    EXPECT_GT(paper.count(GREY), 500) << "the text is not seen";
    EXPECT_EQ(paper.at(5, 5), WHITE);
}

TEST(PdfPart, aMissingPageLeavesNoPath) {
    Paper paper;
    cairo_t* cr = paper.cr.get();
    cairo_rectangle(cr, 0, 0, 100, 100);  // Nor does it paint what was there before
    xoj::view::PdfPart().paintTo(cr, WIDTH, HEIGHT);
    EXPECT_EQ(paper.at(50, 50), WHITE);
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_rectangle(cr, 10, 10, 20, 20);
    cairo_fill(cr);
    EXPECT_EQ(paper.count(BLACK), 400) << "the text is a part of what is drawn next";
}

TEST(PdfPart, aHiddenPdfIsNotMissing) {
    Paper paper;
    DocumentView().drawPage(pdfPage(), paper.cr.get(), true, xoj::view::BACKGROUND_WITHOUT_PDF);
    EXPECT_EQ(paper.count(WHITE), WIDTH * HEIGHT);
}
