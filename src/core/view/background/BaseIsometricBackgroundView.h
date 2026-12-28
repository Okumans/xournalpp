/*
 * Xournal++
 *
 * Base class for isometric backgrounds
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cairo.h>  // for cairo_t

#include "util/Color.h"  // for Color

#include "OneColorBackgroundView.h"  // for OneColorBackgroundView
#include "SnapGrid.h"                // for SnapGrid

class BackgroundConfig;

namespace xoj::view {
class BaseIsometricBackgroundView: public OneColorBackgroundView {
public:
    BaseIsometricBackgroundView(double pageWidth, double pageHeight, Color backgroundColor,
                                const BackgroundConfig& config, double defaultLineWidth);
    virtual ~BaseIsometricBackgroundView() = default;

    virtual void draw(cairo_t* cr) const override;

    /// The corners and the middles of the upright sides of the triangles
    static SnapGrid snapGrid(double pageWidth, double pageHeight, const BackgroundConfig& config);

private:
    /// Where the triangles are on a page: centred, one side length away from the edges at least
    struct Layout {
        double xstep, ystep;
        int cols, rows;
        double xOffset, yOffset;
    };
    static Layout layout(double pageWidth, double pageHeight, double triangleSize);

protected:
    /// Of the lines or dots which paintGrid() leaves in the path
    virtual double strokeWidth() const { return lineWidth; }

protected:
    virtual void paintGrid(cairo_t* cr, int cols, int rows, double xstep, double ystep, double xOffset,
                           double yOffset) const = 0;

protected:
    constexpr static double DEFAULT_TRIANGLE_SIZE = 14.17;  // 5mm
    double triangleSize = DEFAULT_TRIANGLE_SIZE;

    constexpr static Color DEFAULT_LINE_COLOR = Colors::xopp_silver;
    constexpr static Color ALT_DEFAULT_LINE_COLOR = Colors::xopp_darkslategray;
};
};  // namespace xoj::view
