#include "PageTransform.h"

#include <algorithm>  // for min, max, clamp
#include <cmath>      // for abs

using xoj::util::Point;
using xoj::util::Rectangle;

namespace xoj {

namespace {
/// Sizes come from files with rounded numbers
constexpr double SIZE_TOLERANCE = 0.01;
constexpr double EPSILON = 1e-9;

Point<double> turn(Point<double> p, int degreesCW) {
    switch (degreesCW) {
        case 90:
            return {-p.y, p.x};
        case 180:
            return {-p.x, -p.y};
        case 270:
            return {p.y, -p.x};
        default:
            return p;
    }
}

/// Turning moves a page out of its place: where its top left corner goes back to
Point<double> cornerShift(PageSize page, int degreesCW) {
    return {degreesCW == 90  ? page.height :
            degreesCW == 180 ? page.width :
                               0.0,
            degreesCW == 270 ? page.width :
            degreesCW == 180 ? page.height :
                               0.0};
}
}  // namespace

int normalizeDegrees(int degreesCW) { return ((degreesCW % 360) + 360) % 360; }

PageSize turned(PageSize page, int degreesCW) {
    return normalizeDegrees(degreesCW) % 180 == 0 ? page : PageSize{page.height, page.width};
}

bool nearlyEqual(PageSize a, PageSize b) {
    return std::abs(a.width - b.width) < SIZE_TOLERANCE && std::abs(a.height - b.height) < SIZE_TOLERANCE;
}

PageTransform PageTransform::turning(PageSize page, int degreesCW) {
    const int degrees = normalizeDegrees(degreesCW);
    return {degrees, 1.0, cornerShift(page, degrees), turned(page, degrees)};
}

Point<double> PageTransform::apply(Point<double> p) const {
    const auto t = turn(p, this->degreesCW);
    return {t.x * this->scale + this->shift.x, t.y * this->scale + this->shift.y};
}

Rectangle<double> PageTransform::apply(const Rectangle<double>& r) const {
    const auto a = apply(Point<double>{r.x, r.y});
    const auto b = apply(Point<double>{r.x + r.width, r.y + r.height});
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x), std::abs(a.y - b.y)};
}

Point<double> PageTransform::invert(Point<double> p) const {
    return turn({(p.x - this->shift.x) / this->scale, (p.y - this->shift.y) / this->scale},
                normalizeDegrees(-this->degreesCW));
}

bool PageTransform::keepsContent() const {
    return this->degreesCW == 0 && std::abs(this->scale - 1.0) < EPSILON && std::abs(this->shift.x) < EPSILON &&
           std::abs(this->shift.y) < EPSILON;
}

bool PageTransform::isIdentityFor(PageSize page) const { return keepsContent() && nearlyEqual(this->size, page); }

PageTransform PageChange::forPage(PageSize page) const {
    auto res = PageTransform::turning(page, this->degreesCW);
    const PageSize before = res.size;
    if (before.width <= 0 || before.height <= 0) {
        return res;  // A damaged page: there is nothing to go by
    }

    if (this->size) {
        // Sizes that only differ by rounding would scale the page for nothing
        res.size = nearlyEqual(*this->size, before) ? before : *this->size;
    } else if (this->factor != 1.0) {
        // One factor for both directions, or the page would be distorted
        const double low = MIN_PAGE_LENGTH / std::min(before.width, before.height);
        const double high = MAX_PAGE_LENGTH / std::max(before.width, before.height);
        const double f = std::min(std::max(this->factor, std::min(low, 1.0)), std::max(high, 1.0));
        res.size = {before.width * f, before.height * f};
    }

    Point<double> place{(res.size.width - before.width) * this->anchor.x,
                        (res.size.height - before.height) * this->anchor.y};
    if (this->fit == Fit::SCALE) {
        res.scale = std::min(res.size.width / before.width, res.size.height / before.height);
        place = {(res.size.width - before.width * res.scale) / 2, (res.size.height - before.height * res.scale) / 2};
    }
    res.shift = {res.shift.x * res.scale + place.x, res.shift.y * res.scale + place.y};
    return res;
}

}  // namespace xoj
