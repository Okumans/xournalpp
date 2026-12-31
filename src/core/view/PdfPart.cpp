#include "PdfPart.h"

#include <string>   // for string
#include <utility>  // for move

#include "model/PageType.h"   // for PageType
#include "model/XojPage.h"    // for XojPage
#include "util/Assert.h"      // for xoj_assert
#include "util/i18n.h"        // for _
#include "view/Mask.h"        // for Mask
#include "view/RenderPlan.h"  // for coversArea

using namespace xoj::view;

static void paintMissingPage(cairo_t* cr, double pageWidth, double pageHeight) {
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 26);

    cairo_set_source_rgb(cr, 0.8, 0.8, 0.8);

    cairo_text_extents_t extents = {0};
    std::string strMissing = _("PDF background missing");

    cairo_text_extents(cr, strMissing.c_str(), &extents);
    cairo_new_path(cr);
    cairo_move_to(cr, pageWidth / 2 - extents.width / 2, pageHeight / 2 - extents.height / 2);
    cairo_text_path(cr, strMissing.c_str());
    cairo_fill(cr);
}

std::optional<PdfPartRequest> PdfPartRequest::of(const XojPage& page, cairo_t* cr, VisibilityTreatment visibility) {
    if (!page.getBackgroundType().isPdfPage() || (!visibility && !page.isLayerVisible(0))) {
        return std::nullopt;
    }
    cairo_matrix_t matrix = {0};
    cairo_get_matrix(cr, &matrix);
    xoj_assert(matrix.xx == matrix.yy && matrix.xy == 0.0 && matrix.yx == 0.0);  // Homothety matrix
    double scaleX;
    double scaleY;
    cairo_surface_get_device_scale(cairo_get_target(cr), &scaleX, &scaleY);
    xoj_assert(scaleX == scaleY);
    Range clip;
    cairo_clip_extents(cr, &clip.minX, &clip.minY, &clip.maxX, &clip.maxY);
    return PdfPartRequest{page.getPdfPageNr(), matrix.xx * scaleX, clip, page.getWidth(), page.getHeight()};
}

PdfPart::PdfPart(PdfPartRequest request, std::shared_ptr<const Mask> picture, XojPdfDocument pdf):
        request(std::move(request)), picture(std::move(picture)), pdf(std::move(pdf)) {}

bool PdfPart::fits(const PdfPartRequest& other) const {
    return request && request->pdfPageNo == other.pdfPageNo && request->zoom == other.zoom &&
           request->pageWidth == other.pageWidth && request->pageHeight == other.pageHeight &&
           coversArea(request->clip, other.clip);
}

bool PdfPart::isOf(const XojPdfDocument& other) const { return this->pdf == other; }

void PdfPart::paintTo(cairo_t* cr, double pageWidth, double pageHeight) const {
    if (!picture) {
        paintMissingPage(cr, pageWidth, pageHeight);
    } else if (picture->isInitialized()) {  // else the clip leaves nothing of the page
        picture->paintTo(cr);
    }
}
