#include "PaperSizeModel.h"

#include <algorithm>  // for min, max, clamp
#include <cmath>      // for abs
#include <numbers>    // for sqrt2
#include <utility>    // for swap

using xoj::PageSize;

namespace {
/// The long side to the short one
std::optional<double> valueOf(PaperRatio ratio) {
    switch (ratio) {
        case PaperRatio::SQUARE:
            return 1.0;
        case PaperRatio::R4_3:
            return 4.0 / 3.0;
        case PaperRatio::R3_2:
            return 3.0 / 2.0;
        case PaperRatio::R16_9:
            return 16.0 / 9.0;
        case PaperRatio::R16_10:
            return 16.0 / 10.0;
        case PaperRatio::A_SERIES:
            return std::numbers::sqrt2;
        case PaperRatio::LETTER:
            return 11.0 / 8.5;
        case PaperRatio::FREE:
        case PaperRatio::ORIGINAL:
        case PaperRatio::CURRENT:
            break;
    }
    return std::nullopt;
}

double longToShort(PageSize s) { return std::max(s.width, s.height) / std::min(s.width, s.height); }

/// The A sizes are rounded to millimetres: A5 is off by 0.005
constexpr double RATIO_TOLERANCE = 0.006;
}  // namespace

PaperSizeModel::PaperSizeModel(PageSize originalSize): original(originalSize) {
    // A damaged page. There is no size to divide by.
    this->original.width = std::max(this->original.width, 1.0);
    this->original.height = std::max(this->original.height, 1.0);
    reset();
}

auto PaperSizeModel::isLandscape() const -> std::optional<bool> {
    if (std::abs(this->size.width - this->size.height) < 0.01) {
        return std::nullopt;
    }
    return this->size.width > this->size.height;
}

auto PaperSizeModel::getScale() const -> double {
    const PageSize before = xoj::turned(this->original, this->degrees);
    return std::min(this->size.width / before.width, this->size.height / before.height);
}

auto PaperSizeModel::getMinLength() const -> double {
    return std::min({xoj::MIN_PAGE_LENGTH, this->original.width, this->original.height});
}

auto PaperSizeModel::getMaxLength() const -> double {
    return std::max({xoj::MAX_PAGE_LENGTH, this->original.width, this->original.height});
}

auto PaperSizeModel::limited(PageSize s) const -> PageSize {
    const double low = getMinLength();
    const double high = getMaxLength();
    const double shortSide = std::min(s.width, s.height);
    const double longSide = std::max(s.width, s.height);
    double f = 1.0;
    if (shortSide < low) {
        f = low / shortSide;
    }
    if (longSide * f > high) {
        f = high / longSide;
    }
    return {std::clamp(s.width * f, low, high), std::clamp(s.height * f, low, high)};
}

void PaperSizeModel::choose(PageSize newSize) {
    if (newSize == this->size) {
        return;
    }
    this->size = newSize;
    this->factor.reset();
    this->landscape = isLandscape().value_or(this->landscape);
}

void PaperSizeModel::setWidth(double width) {
    width = std::clamp(width, getMinLength(), getMaxLength());
    choose(isRatioLocked() ? limited({width, width / this->aspect}) : PageSize{width, this->size.height});
}

void PaperSizeModel::setHeight(double height) {
    height = std::clamp(height, getMinLength(), getMaxLength());
    choose(isRatioLocked() ? limited({height * this->aspect, height}) : PageSize{this->size.width, height});
}

void PaperSizeModel::setPaper(PageSize paper) {
    choose(limited(paper));
    this->ratio = findRatio();
    this->aspect = this->size.width / this->size.height;
}

auto PaperSizeModel::findRatio() const -> PaperRatio {
    const double value = longToShort(this->size);
    PaperRatio best = PaperRatio::CURRENT;
    double distance = RATIO_TOLERANCE;
    for (auto r: PAPER_RATIOS) {
        if (const auto v = valueOf(r); v && std::abs(*v - value) < distance) {
            best = r;
            distance = std::abs(*v - value);
        }
    }
    return best;
}

void PaperSizeModel::setRatio(PaperRatio newRatio) {
    this->ratio = newRatio;
    if (newRatio == PaperRatio::FREE) {
        return;
    }
    if (newRatio == PaperRatio::CURRENT) {
        this->aspect = this->size.width / this->size.height;
        return;
    }
    const double value = valueOf(newRatio).value_or(longToShort(this->original));
    this->aspect = this->landscape ? value : 1.0 / value;
    setWidth(this->size.width);
}

void PaperSizeModel::setRatioLocked(bool locked) {
    if (locked == isRatioLocked()) {
        return;
    }
    if (!locked) {
        this->ratio = PaperRatio::FREE;
        return;
    }
    const bool asBefore = std::abs(longToShort(this->size) - longToShort(this->original)) < 1e-6;
    this->ratio = asBefore ? PaperRatio::ORIGINAL : findRatio();
    this->aspect = this->size.width / this->size.height;  // Locking does not change the size
}

void PaperSizeModel::setLandscape(bool newLandscape) {
    if (isLandscape().value_or(newLandscape) != newLandscape) {
        this->aspect = 1.0 / this->aspect;
        choose({this->size.height, this->size.width});
    }
    this->landscape = newLandscape;
}

void PaperSizeModel::setScale(double scale) {
    const PageSize before = xoj::turned(this->original, this->degrees);
    scale = std::max(scale, 1e-6);
    const PageSize wanted = limited({before.width * scale, before.height * scale});
    this->factor = wanted.width / before.width;
    this->size = {before.width * *this->factor, before.height * *this->factor};
    this->landscape = isLandscape().value_or(this->landscape);
    if (isRatioLocked()) {
        this->ratio = PaperRatio::ORIGINAL;
        this->aspect = this->size.width / this->size.height;
    }
}

void PaperSizeModel::turn(int degreesCW) {
    this->degrees = xoj::normalizeDegrees(this->degrees + degreesCW);
    if (xoj::normalizeDegrees(degreesCW) % 180 != 0) {
        std::swap(this->size.width, this->size.height);
        this->aspect = 1.0 / this->aspect;
        this->landscape = !this->landscape;
    }
}

void PaperSizeModel::reset() {
    this->size = this->original;
    this->ratio = PaperRatio::FREE;
    this->aspect = this->size.width / this->size.height;
    this->degrees = 0;
    this->factor = 1.0;
    this->landscape = this->size.width > this->size.height;
}
