/*
 * Xournal++
 *
 * A page which is rendered in parts looks like the page rendered as a whole
 *
 * @license GNU GPLv2 or later
 */

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include <cairo-pdf.h>
#include <cairo.h>
#include <gtest/gtest.h>

#include "control/PdfCache.h"
#include "control/settings/Settings.h"
#include "model/Document.h"
#include "model/DocumentWrite.h"
#include "model/Layer.h"
#include "model/LineStyle.h"
#include "model/PageType.h"
#include "model/Stroke.h"
#include "model/XojPage.h"
#include "pdf/base/XojPdfDocument.h"
#include "util/Range.h"
#include "util/raii/CairoWrappers.h"
#include "view/DocumentView.h"
#include "view/Mask.h"
#include "view/RenderPlan.h"

#include "DrawWithPdf.h"
#include "filesystem.h"

namespace {
constexpr double WIDTH = 595;
constexpr double HEIGHT = 842;
/// cairo puts letters on quarters of a pixel. One which is right between two of them may go to the other one at another
/// distance from the origin (seen with cairo 1.18.0 on ARM): its edges differ by a quarter
constexpr int LETTERS = 64;

XojPdfDocument somePdf() {
    auto data = std::make_unique<std::string>();
    xoj::util::CairoSurfaceSPtr surface(cairo_pdf_surface_create_for_stream(
                                                [](void* out, const unsigned char* bytes, unsigned int n) {
                                                    static_cast<std::string*>(out)->append(
                                                            reinterpret_cast<const char*>(bytes), n);
                                                    return CAIRO_STATUS_SUCCESS;
                                                },
                                                data.get(), WIDTH, HEIGHT),
                                        xoj::util::adopt);
    xoj::util::CairoSPtr cr(cairo_create(surface.get()), xoj::util::adopt);
    cairo_set_font_size(cr.get(), 11);
    for (int i = 0; i < 40; ++i) {
        cairo_move_to(cr.get(), 40, 40 + i * 19);
        cairo_show_text(cr.get(), "Some words which go from the left of the page to the right of it, line by line");
        cairo_set_source_rgba(cr.get(), i / 40.0, 0.4, 0.7, 0.6);
        cairo_arc(cr.get(), 60 + i * 12, 60 + i * 17, 25, 0, 5);
        cairo_stroke(cr.get());
    }
    cairo_surface_finish(surface.get());
    XojPdfDocument doc;
    GError* err = nullptr;
    EXPECT_TRUE(doc.load(std::move(data), "", &err)) << (err ? err->message : "");
    g_clear_error(&err);
    return doc;
}

std::unique_ptr<Stroke> stroke(StrokeTool tool, double width, Color color, int fill, double y, bool pressure = false) {
    auto s = std::make_unique<Stroke>();
    s->setToolType(tool);
    s->setWidth(width);
    s->setColor(color);
    s->setFill(fill);
    for (int i = 0; i <= 30; ++i) {
        const double x = 20.3 + i * 18.1;
        const double dy = (i % 5) * 31.7;
        s->addPoint(pressure ? Point(x, y + dy, 1 + i % 4) : Point(x, y + dy));
    }
    return s;
}

class PageInPartsTest: public ::testing::Test {
protected:
    PageRef page(PageType type) {
        auto page = std::make_shared<XojPage>(WIDTH, HEIGHT);
        static Document none(nullptr);
        const auto write = DocumentWrite::unshared(none);
        if (type.isPdfPage()) {
            page->setBackgroundPdfPageNr(write, 0);
        } else {
            page->setBackgroundType(write, type);
        }
        auto* layer = new Layer();
        LineStyle dashes;
        dashes.setDashes({7, 3});
        auto dashed = stroke(StrokeTool::PEN, 2.3, Color(0xff336699U), -1, 60);
        dashed->setLineStyle(dashes);
        layer->addElement(write, std::move(dashed));
        layer->addElement(write, stroke(StrokeTool::PEN, 1.4, Color(0xffaa2200U), -1, 200, true));
        layer->addElement(write, stroke(StrokeTool::PEN, 1.4, Color(0xff00aa22U), 100, 320));
        layer->addElement(write, stroke(StrokeTool::HIGHLIGHTER, 14, Color(0xffffff00U), -1, 250));
        layer->addElement(write, stroke(StrokeTool::HIGHLIGHTER, 9, Color(0xff00ffffU), 128, 480));
        page->addLayer(write, layer);
        return page;
    }

    /// The tile (or the page) at the full zoom, as a render job makes it
    xoj::view::Mask render(const PageRef& page, const Range& area, double zoom, int scale, PdfCache* cache,
                           bool fadeSilent) {
        xoj::view::Mask mask(scale, area, zoom, CAIRO_CONTENT_COLOR_ALPHA);
        DocumentView view;
        view.setMarkAudioStroke(fadeSilent);
        xoj::test::drawWithPdf(view, *cache, page, mask.get());
        cairo_surface_flush(mask.getSurface());
        return mask;
    }

    void compare(const PageRef& page, double zoom, int scale, bool fadeSilent = false, int tolerance = 17) {
        const fs::path file = fs::temp_directory_path() / "xoj-page-in-parts.xml";
        Settings settings(file);
        const XojPdfDocument pdf = somePdf();
        PdfCache wholeCache(pdf, &settings);
        PdfCache partCache(pdf, &settings);
        const Range all(0, 0, WIDTH, HEIGHT);
        ASSERT_GT(WIDTH * HEIGHT * zoom * zoom * scale * scale, xoj::view::WHOLE_PAGE_PIXELS);
        const auto whole = render(page, all, zoom, scale, &wholeCache, fadeSilent);
        const int w = whole.getPixelWidth();
        const int stride = cairo_image_surface_get_stride(whole.getSurface());
        const auto* wholeData = cairo_image_surface_get_data(whole.getSurface());

        size_t differing = 0;
        int worst = 0;
        Range place;
        const double stepX = WIDTH / 2.7;
        const double stepY = HEIGHT / 3.3;
        for (double y = 0; y < HEIGHT; y += stepY) {
            for (double x = 0; x < WIDTH; x += stepX) {
                const auto part = render(page, Range(x, y, x + stepX, y + stepY).intersect(all), zoom, scale,
                                         &partCache, fadeSilent);
                const int px = part.getXOffset() * scale;
                const int py = part.getYOffset() * scale;
                const int partStride = cairo_image_surface_get_stride(part.getSurface());
                for (int row = 0; row < part.getPixelHeight(); ++row) {
                    const auto* a = cairo_image_surface_get_data(part.getSurface()) + row * partStride;
                    const auto* b = wholeData + (py + row) * stride + px * 4;
                    for (int i = 0; i < 4 * std::min(part.getPixelWidth(), w - px); ++i) {
                        const int d = std::abs(int(a[i]) - int(b[i]));
                        differing += d > 0;
                        if (d > worst) {
                            worst = d;
                            place = Range(px + i / 4, py + row, px + i / 4, py + row);
                        }
                    }
                }
            }
        }
        // cairo itself draws the edge of a slanted line a little differently at another distance from the origin: by up
        // to one of its 15 lines of a pixel. What is cut off or in the wrong place differs by far more
        EXPECT_LE(worst, tolerance) << "at " << place.minX / zoom / scale << ", " << place.minY / zoom / scale;
        EXPECT_LT(differing, static_cast<size_t>(w) * whole.getPixelHeight() / 100);
        std::error_code ec;
        fs::remove(file, ec);
    }
};
}  // namespace

TEST_F(PageInPartsTest, ruled) { compare(page(PageType(PageType::LINED)), 4.37, 1); }
TEST_F(PageInPartsTest, graphAtScaleTwo) { compare(page(PageType("graph")), 3.1, 2); }
TEST_F(PageInPartsTest, pdf) { compare(page(PageType(PageType::PDF)), 4.37, 1, false, LETTERS); }
TEST_F(PageInPartsTest, pdfAtScaleTwo) { compare(page(PageType(PageType::PDF)), 2.61, 2, false, LETTERS); }
TEST_F(PageInPartsTest, fadedStrokes) { compare(page(PageType(PageType::LINED)), 4.37, 1, true); }
