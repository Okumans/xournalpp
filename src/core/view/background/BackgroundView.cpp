#include "BackgroundView.h"

#include <glib.h>  // for g_warning

#include "model/BackgroundConfig.h"                  // for BackgroundConfig
#include "model/PageType.h"                          // for PageType
#include "model/XojPage.h"                           // for XojPage
#include "view/PdfPart.h"                            // for PdfPart
#include "view/background/OneColorBackgroundView.h"  // for OneColorBackgrou...

#include "ImageBackgroundView.h"                    // for ImageBackgroundView
#include "PagePattern.h"                            // for findPagePattern
#include "PlainBackgroundView.h"                    // for PlainBackgroundView
#include "TransparentCheckerboardBackgroundView.h"  // for TransparentCheck...

using namespace xoj::view;

bool BackgroundView::drawRuled(cairo_t* cr, double width, double height, Color backgroundColor, const PageType& pt,
                               double lineWidthFactor) {
    if (pt.isSpecial()) {
        g_warning("BackgroundView::drawRuled: %s is no pattern", pt.id.c_str());
        return false;
    }
    if (const auto pattern = findPagePattern(pt.id)) {
        pattern->draw(cr, {width, height, backgroundColor, lineWidthFactor}, BackgroundConfig(pt.config));
    } else {
        PlainBackgroundView(width, height, backgroundColor).draw(cr);
    }
    return true;
}

void BackgroundView::drawPaper(cairo_t* cr, ConstPageRef page, VisibilityTreatment visibility) {
    BackgroundFlags flags = BACKGROUND_FORCE_PAINT_BACKGROUND_COLOR_ONLY;
    flags.forceVisible = visibility;
    drawForPage(cr, page, flags);
    // PDF pages are rendered on white, whatever the page's colour is
    if (page->getBackgroundType().isPdfPage() && (visibility || page->isLayerVisible(0))) {
        PlainBackgroundView(page->getWidth(), page->getHeight(), Colors::white).draw(cr);
    }
}

void BackgroundView::drawForPage(cairo_t* cr, ConstPageRef page, BackgroundFlags bgFlags, const PdfPart* pdfPart) {
    const double width = page->getWidth();
    const double height = page->getHeight();
    if (!bgFlags.forceVisible && !page->isLayerVisible(0)) {
        TransparentCheckerboardBackgroundView(width, height).draw(cr);
        return;
    }

    const auto pt = page->getBackgroundType();
    if (pt.isImagePage()) {
        if (bgFlags.showImage) {
            ImageBackgroundView(width, height, page->getBackgroundImage()).draw(cr);
            return;
        }
    } else if (pt.isPdfPage()) {
        if (bgFlags.showPDF) {
            if (!pdfPart) {
                g_warning("BackgroundView::drawForPage: nobody has rendered the PDF of the page");
            }
            (pdfPart ? *pdfPart : PdfPart()).paintTo(cr, width, height);
            return;
        }
    } else if (bgFlags.showRuling) {
        drawRuled(cr, width, height, page->getBackgroundColor(), pt);
        return;
    }

    if (bgFlags.forceBackgroundColor) {
        PlainBackgroundView(width, height, page->getBackgroundColor()).draw(cr);
    }
}
