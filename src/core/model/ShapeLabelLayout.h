/*
 * Xournal++
 *
 * Pure geometry of the text label of a live shape: where it sits and how wide it wraps
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include "util/Point.h"  // for Point

#include "ShapeGeometry.h"  // for Frame, OutlinePath
#include "ShapeTypes.h"     // for ShapeKind

class Text;

namespace xoj::shape {
/// Padding between a closed shape's outline and its label, on each side (pt)
constexpr double LABEL_PADDING = 6.0;
/// Label fonts larger than this read from a file or the clipboard are taken as corrupt (pt)
constexpr double MAX_LABEL_FONT_SIZE = 1000;
/// Wrap width of the label of a linear shape (pt)
constexpr double LINEAR_LABEL_MAX_WIDTH = 200;
/// The body of a linear shape is cut this far around its label (pt)
constexpr double LINEAR_LABEL_GAP = 4.0;

/// Where a label goes, in page coordinates. The text block is `wrapWidth` wide and centred on `centre`, then rotated
/// by `angle` (radians) around `centre`.
struct LabelBox {
    xoj::util::Point<double> centre;
    double wrapWidth = 0;
    double angle = 0;
};

/// The inner box of a closed shape: width w - 2p for a rectangle, w / 2 for a diamond, w / sqrt(2) for an ellipse.
/// Never narrower than 1 pt.
auto closedLabelBox(ShapeKind kind, const Frame& frame) -> LabelBox;

/// Height of the inner box of a closed shape: h - 2p, h / 2 or h / sqrt(2). Negative for a frame too small to hold
/// anything.
double innerHeight(ShapeKind kind, double frameHeight);

/// The frame height whose inner box is `textHeight` tall. Inverse of innerHeight.
double heightToFit(ShapeKind kind, double textHeight);

/// The arc-length midpoint of the body path of a linear shape, unrotated, wrapping at LINEAR_LABEL_MAX_WIDTH
auto linearLabelBox(const OutlinePath& body) -> LabelBox;

/// Whether two labels (nullptr = none) look and read the same: text, style runs, base font, colour, alignment and
/// justify. The wrap width and the position belong to the shape and are not compared.
bool sameLabel(const Text* a, const Text* b);
}  // namespace xoj::shape
