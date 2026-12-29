/*
 * Xournal++
 *
 * The mark of the selected object which stays where it is while the others are lined up with it: a thick frame and a
 * pin. One layout is the source for painting and for the repaint bounds.
 *
 * All values are in view pixels: the mark has the same size at every zoom.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>  // for array

#include <cairo.h>  // for cairo_t

#include "util/Color.h"  // for Color
#include "util/Point.h"  // for Point
#include "util/Range.h"  // for Range

namespace SelectionPin {

namespace Metrics {
constexpr double FRAME_GAP = 5;     ///< from the object to the middle of the frame's line
constexpr double FRAME_STROKE = 3;  ///< heavier than the box of the selection and the outline of its handles
constexpr double RADIUS = 10.5;
constexpr double INSET = 26;     ///< from the corner of the frame to the middle of the pin: beside a resize handle
constexpr double LIFT_GAP = 3;   ///< between the frame of a small object and its pin
constexpr double MIN_SIDE = 40;  ///< of an object which the pin does not hide when it sits on the frame
}  // namespace Metrics

/// Top left, top right, bottom right, bottom left, before the object is turned
using Corners = std::array<xoj::util::Point<double>, 4>;

struct Layout {
    Corners frame;
    xoj::util::Point<double> pin;

    /// Everything which is painted
    Range bounds() const;
};

/**
 * @param object the box around the object, as the selection shows it
 * @param pageWidth, pageHeight the pin of an object on the page is kept on the page as well
 */
Layout computeLayout(const Corners& object, double pageWidth, double pageHeight);

void paint(cairo_t* cr, const Layout& layout, Color accent);

}  // namespace SelectionPin
