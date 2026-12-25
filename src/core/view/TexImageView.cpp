#include "TexImageView.h"

#include <cairo.h>  // for cairo_paint_with_alpha, cairo_scale

#include "model/TexImage.h"  // for TexImage
#include "util/Matrix.h"     // for Matrix
#include "util/raii/CairoWrappers.h"
#include "view/View.h"  // for Context, OPACITY_NO_AUDIO, view

using namespace xoj::view;

TexImageView::TexImageView(const TexImage* texImage): texImage(texImage) {}

TexImageView::~TexImageView() = default;

void TexImageView::draw(const Context& ctx) const {
    cairo_t* cr = ctx.cr;
    xoj::util::CairoSaveGuard save(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    texImage->getTransformation().transformCairo(cr);

    if (const auto& pdf = texImage->getPdf()) {
        const auto surfType = cairo_surface_get_type(cairo_get_target(cr));
        const bool forPrinting = surfType == CAIRO_SURFACE_TYPE_PDF || surfType == CAIRO_SURFACE_TYPE_PS ||
                                 surfType == CAIRO_SURFACE_TYPE_SVG || surfType == CAIRO_SURFACE_TYPE_SCRIPT ||
                                 surfType == CAIRO_SURFACE_TYPE_WIN32_PRINTING || surfType == CAIRO_SURFACE_TYPE_XML ||
                                 surfType == CAIRO_SURFACE_TYPE_RECORDING;

        // Make TeX images translucent when highlighting audio strokes as they can not have audio
        if (ctx.fadeOutNonAudio) {
            /**
             * Switch to a temporary surface, render the page, then switch back.
             * This sets the current pattern to the temporary surface.
             */
            cairo_push_group(cr);
            pdf->render(cr, forPrinting);
            cairo_pop_group_to_source(cr);

            // paint the temporary surface with opacity level
            cairo_paint_with_alpha(cr, OPACITY_NO_AUDIO);
        } else {
            pdf->render(cr, forPrinting);
        }
    } else if (cairo_surface_t* img = texImage->getImage(); img != nullptr) {
        cairo_set_source_surface(cr, img, 0, 0);

        // Make TeX images translucent when highlighting audio strokes as they can not have audio
        if (ctx.fadeOutNonAudio) {
            cairo_paint_with_alpha(cr, OPACITY_NO_AUDIO);
        } else {
            cairo_paint(cr);
        }
    }
}
