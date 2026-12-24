/*
 * Xournal++
 *
 * Turning and resizing whole pages: where the content of a page goes. Pure geometry.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <optional>  // for optional

#include "util/Matrix.h"     // for Matrix
#include "util/Point.h"      // for Point
#include "util/Rectangle.h"  // for Rectangle
#include "util/Size.h"       // for Size

namespace xoj {

using PageSize = xoj::util::Size<double>;

/// In points. The largest size is the one of the PDF format.
constexpr double MIN_PAGE_LENGTH = 10.0;
constexpr double MAX_PAGE_LENGTH = 14400.0;

/// What becomes of one page. Page coordinates start at the top left corner, the y axis points down.
struct PageTransform {
    int degreesCW = 0;                 ///< 0, 90, 180 or 270: comes first
    double scale = 1.0;                ///< Then, about the origin
    xoj::util::Point<double> shift{};  ///< And last
    PageSize size{};                   ///< The new page

    /// Only turns a page of the given size
    static PageTransform turning(PageSize page, int degreesCW);

    /// The place of a point of the old page on the new one
    xoj::util::Point<double> apply(xoj::util::Point<double> p) const;
    xoj::util::Rectangle<double> apply(const xoj::util::Rectangle<double>& r) const;
    /// The place on the old page of a point of the new one
    xoj::util::Point<double> invert(xoj::util::Point<double> p) const;

    /// Whether the content stays where it is. The page may have another size.
    bool keepsContent() const;
    /// Whether a page of the given size stays as it is
    bool isIdentityFor(PageSize page) const;
};

/// The equivalent of an angle (a multiple of 90) in {0, 90, 180, 270}
int normalizeDegrees(int degreesCW);
/// The size of a page once turned
PageSize turned(PageSize page, int degreesCW);
/// Whether two sizes are the same but for rounding
bool nearlyEqual(PageSize a, PageSize b);

/// What the user asks for. Gives a PageTransform for a page of any size.
struct PageChange {
    enum class Fit {
        SCALE,  ///< Scaled evenly to fit into the page, and centred
        KEEP    ///< As large as before: the page gets margins or cuts something off
    };

    int degreesCW = 0;
    /// The same size for every page. Without one, each page has its own size (once turned), times factor.
    std::optional<PageSize> size{};
    double factor = 1.0;
    Fit fit = Fit::KEEP;
    /// For Fit::KEEP, where the content stays: 0 = left or top, 0.5 = centre, 1 = right or bottom
    xoj::util::Point<double> anchor{0.0, 0.0};
    /// Whether the annotations are transformed along with the background. Otherwise they stay as they are.
    bool annotations = true;

    PageTransform forPage(PageSize page) const;
};

}  // namespace xoj
