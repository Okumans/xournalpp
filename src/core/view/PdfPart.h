/*
 * Xournal++
 *
 * What of a page of a PDF is needed for a drawing, and the picture of it
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <memory>    // for shared_ptr
#include <optional>  // for optional

#include <cairo.h>  // for cairo_t

#include "pdf/base/XojPdfDocument.h"          // for XojPdfDocument
#include "util/Range.h"                       // for Range
#include "view/background/BackgroundFlags.h"  // for VisibilityTreatment

class XojPage;

namespace xoj::view {
class Mask;

/// Says all that the render of the PDF needs: the document is not locked meanwhile, and the page may change
struct PdfPartRequest {
    size_t pdfPageNo;
    /// Pixels per page unit, including the scale of the target device
    double zoom;
    /// What is drawn of the page, in its coordinates
    Range clip;
    double pageWidth;
    double pageHeight;

    /// What drawing the background of the page on this context needs. Nothing if no PDF is seen there. To be called
    /// with the document locked
    static std::optional<PdfPartRequest> of(const XojPage& page, cairo_t* cr,
                                            VisibilityTreatment visibility = USE_DOCUMENT_VISIBILITY);
};

/// The picture made for a request. It stays as long as somebody has it, whatever the cache drops
class PdfPart {
public:
    /// Fits nothing
    PdfPart() = default;
    /// @param picture null if the PDF has no such page
    PdfPart(PdfPartRequest request, std::shared_ptr<const Mask> picture, XojPdfDocument pdf);

    /// Whether it is right for this request too, which may be for a smaller area. Of the same PDF: see isOf()
    bool fits(const PdfPartRequest& other) const;
    /// Whether it was made from this PDF: an edit may have given the document another one
    bool isOf(const XojPdfDocument& other) const;
    void paintTo(cairo_t* cr, double pageWidth, double pageHeight) const;

private:
    std::optional<PdfPartRequest> request;
    std::shared_ptr<const Mask> picture;
    XojPdfDocument pdf;
};
}  // namespace xoj::view
