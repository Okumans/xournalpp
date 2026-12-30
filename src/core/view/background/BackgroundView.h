/*
 * Xournal++
 *
 * Displays a background
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_t

#include "model/PageRef.h"  // for ConstPageRef
#include "util/Color.h"     // for Color

#include "BackgroundFlags.h"

class PageType;

namespace xoj {
namespace view {
class PdfPart;

class BackgroundView {
public:
    BackgroundView(double pageWidth, double pageHeight): pageWidth(pageWidth), pageHeight(pageHeight) {}
    virtual ~BackgroundView() = default;

    /**
     * @brief Draws the background on the entire mask represented by the cairo context cr
     *
     * Does nothing in the base class - used when the background drawing is suppressed.
     */
    virtual void draw(cairo_t* cr) const {}

    /// Paper and pattern of a page which is neither a PDF nor a picture, over the clip of `cr`. A pattern which is
    /// not there leaves the paper plain
    static bool drawRuled(cairo_t* cr, double width, double height, Color backgroundColor, const PageType& pt,
                          double lineWidthFactor = 1.0);

    static void drawForPage(cairo_t* cr, ConstPageRef page, xoj::view::BackgroundFlags bgFlags,
                            const PdfPart* pdfPart = nullptr);

    /**
     * @brief Draws the page as it looks while its background's content is not there yet
     */
    static void drawPaper(cairo_t* cr, ConstPageRef page, xoj::view::VisibilityTreatment visibility);

protected:
    double pageWidth;
    double pageHeight;
};
};  // namespace view
};  // namespace xoj
