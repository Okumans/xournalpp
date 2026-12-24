/*
 * Xournal++
 *
 * Turns and resizes the pages of an open QPDF. Only with QPDF support.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <map>       // for map
#include <optional>  // for optional
#include <vector>    // for vector

#include <qpdf/DLL.h>
#if QPDF_MAJOR_VERSION == 11 && !defined(POINTERHOLDER_TRANSITION)
#define POINTERHOLDER_TRANSITION 4  // Only used for QPDF 11
#endif
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include "PdfDocumentEditor.h"  // for PdfPageTransform

namespace xoj::pdf {

/// Where the content of a page goes in its user space: scaled about the origin, then moved
struct PdfPlacement {
    double scale = 1.0;
    double dx = 0.0;
    double dy = 0.0;

    double x(double value) const { return value * scale + dx; }
    double y(double value) const { return value * scale + dy; }
    /// First this one, then the next
    PdfPlacement then(const PdfPlacement& next) const { return {scale * next.scale, next.x(dx), next.y(dy)}; }
};

/**
 * A page that gets another size draws its former content as one form XObject, clipped to what was visible:
 * "q <placement> cm /XoppPage Do Q". Further changes replace that line only. A form, unlike a mere matrix in front of
 * the content, also takes patterns and shadings along, and does not mind unbalanced q and Q.
 *
 * The new page always starts at the origin: this application, among others, relies on it for the destinations of links
 * and bookmarks.
 */
class PdfPageTransformer {
public:
    explicit PdfPageTransformer(QPDF& pdf);

    /// @return The number of the transformed page
    size_t transform(const PdfPageTransform& t);
    /// To call once, after the last page
    void finish();

private:
    using ContentIds = std::vector<QPDFObjGen>;

    QPDFPageObjectHelper appendCopyOf(size_t page);
    /// Makes the page draw its content as a form, unless it does or has no content
    void useForm(QPDFPageObjectHelper& page);
    void place(QPDFPageObjectHelper& page, const PdfPlacement& placement);
    void placeDestinations(QPDFObjectHandle object);

    QPDF& pdf;
    QPDFPageDocumentHelper helper;
    std::vector<QPDFPageObjectHelper> pages;
    /// Which pages draw the same content streams. Made when needed.
    std::optional<std::map<ContentIds, std::vector<size_t>>> pagesByContent;
    std::optional<QPDFAcroFormDocumentHelper> forms;
    /// Where the content went of the pages that links and bookmarks lead to
    std::map<QPDFObjGen, PdfPlacement> placedPages;
};

}  // namespace xoj::pdf
