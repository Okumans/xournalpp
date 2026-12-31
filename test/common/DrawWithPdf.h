/*
 * Xournal++
 *
 * Draws a page with the PDF under it, at once and with nothing locked
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>

#include "control/PdfCache.h"
#include "model/XojPage.h"
#include "view/DocumentView.h"
#include "view/PdfPart.h"

namespace xoj::test {

inline void drawWithPdf(DocumentView& view, PdfCache& cache, const ConstPageRef& page, cairo_t* cr) {
    xoj::view::PdfPart pdf;
    if (const auto request = xoj::view::PdfPartRequest::of(*page, cr)) {
        pdf = cache.getPart(*request);
    }
    view.setPdfPart(&pdf);
    view.drawPage(page, cr, false);
    view.setPdfPart(nullptr);
}

/// Of a page of the PDF as large as this, what the context shows of it
inline xoj::view::PdfPartRequest requestFor(cairo_t* cr, size_t pdfPage, double zoom, double width, double height) {
    Range clip;
    cairo_clip_extents(cr, &clip.minX, &clip.minY, &clip.maxX, &clip.maxY);
    return {pdfPage, zoom, clip, width, height};
}

inline void renderPdf(PdfCache& cache, cairo_t* cr, size_t pdfPage, double zoom, double width, double height) {
    cache.getPart(requestFor(cr, pdfPage, zoom, width, height)).paintTo(cr, width, height);
}

}  // namespace xoj::test
