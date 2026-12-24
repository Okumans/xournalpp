/*
 * Xournal++
 *
 * What the user does to the size of a sheet: width, height, ratio, orientation, scale and turns. No widgets.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <optional>  // for optional

#include "model/PageTransform.h"  // for PageSize

/// The proportions to choose from. CURRENT stands for those the sheet had when they were locked.
enum class PaperRatio { FREE, ORIGINAL, SQUARE, R4_3, R3_2, R16_9, R16_10, A_SERIES, LETTER, CURRENT };
constexpr std::array PAPER_RATIOS{PaperRatio::FREE,   PaperRatio::ORIGINAL, PaperRatio::SQUARE, PaperRatio::R4_3,
                                  PaperRatio::R3_2,   PaperRatio::R16_9,    PaperRatio::R16_10, PaperRatio::A_SERIES,
                                  PaperRatio::LETTER, PaperRatio::CURRENT};

/// All lengths are in points. Sizes stay within the limits, for which the ratio is not given up.
class PaperSizeModel {
public:
    explicit PaperSizeModel(xoj::PageSize original);

    xoj::PageSize getSize() const { return size; }
    xoj::PageSize getOriginal() const { return original; }
    PaperRatio getRatio() const { return ratio; }
    bool isRatioLocked() const { return ratio != PaperRatio::FREE; }
    /// No value for a square
    std::optional<bool> isLandscape() const;
    /// How large something of the original sheet can be at most to fit in, 1 being its own size
    double getScale() const;
    /// How far the sheet was turned: 0, 90, 180 or 270
    int getDegrees() const { return degrees; }
    /// The size in terms of the original one, unless a size of its own was chosen
    std::optional<double> getFactor() const { return factor; }

    /// The shortest and the longest side there can be
    double getMinLength() const;
    double getMaxLength() const;

    void setWidth(double width);
    void setHeight(double height);
    /// A paper size: the ratio becomes the one of that size
    void setPaper(xoj::PageSize paper);
    /// Keeps the width and the orientation
    void setRatio(PaperRatio ratio);
    void setRatioLocked(bool locked);
    /// Swaps width and height as needed. The sheet is not turned.
    void setLandscape(bool landscape);
    void setScale(double scale);
    /// Turns the sheet with all that is on it
    void turn(int degreesCW);
    /// Back to the original
    void reset();

private:
    /// Takes over a size chosen by the user
    void choose(xoj::PageSize newSize);
    /// Fits a size into the limits without distorting it, as far as that is possible
    xoj::PageSize limited(xoj::PageSize s) const;
    /// The known ratio of the present size
    PaperRatio findRatio() const;

    xoj::PageSize original;
    xoj::PageSize size;
    PaperRatio ratio = PaperRatio::FREE;
    double aspect = 1.0;  ///< Width to height, while the ratio is locked
    int degrees = 0;
    std::optional<double> factor = 1.0;
    bool landscape = false;  ///< Also remembers the orientation before the sheet became a square
};
