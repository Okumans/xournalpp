/*
 * Xournal++
 *
 * Polymorphic view-layer hover highlight snapshot, safe to hold across frames without referencing live Elements.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <vector>  // for vector

#include <cairo.h>  // for cairo_t

#include "model/ShapeGeometry.h"  // for OutlinePath
#include "util/Color.h"           // for Color
#include "util/Point.h"           // for Point
#include "util/Range.h"           // for Range
#include "util/Rectangle.h"       // for Rectangle

namespace xoj::view {

/// Immutable geometry snapshot for hovering an element on the canvas. Never holds raw `const Element*` across frames.
class HoverHighlight {
public:
    virtual ~HoverHighlight() = default;

    /// Page-coordinate bounds covering the highlight stroke/halo at `zoom`.
    virtual Range bounds(double zoom) const = 0;

    /// Draws the highlight in page coordinates using `color` as the accent.
    virtual void paint(cairo_t* cr, double zoom, Color color) const = 0;

    /// True if `other` has the same highlight type and identical geometry.
    virtual bool equals(const HoverHighlight& other) const = 0;
};

/// Default dashed axis-aligned bounding-box hover highlight for non-Shape elements.
class BoxHoverHighlight final: public HoverHighlight {
public:
    explicit BoxHoverHighlight(xoj::util::Rectangle<double> box);

    Range bounds(double zoom) const override;
    void paint(cairo_t* cr, double zoom, Color color) const override;
    bool equals(const HoverHighlight& other) const override;

    const xoj::util::Rectangle<double>& getBox() const { return box; }

private:
    xoj::util::Rectangle<double> box;
};

/// Path-hugging translucent halo + subtle endpoint rings for linear shapes (Line, Arrow, Double-Arrow).
class LinearShapeHoverHighlight final: public HoverHighlight {
public:
    LinearShapeHoverHighlight(std::vector<xoj::util::Point<double>> shaft, xoj::util::Point<double> start,
                              xoj::util::Point<double> end, double strokeWidth);

    Range bounds(double zoom) const override;
    void paint(cairo_t* cr, double zoom, Color color) const override;
    bool equals(const HoverHighlight& other) const override;

    const std::vector<xoj::util::Point<double>>& getShaft() const { return shaft; }
    xoj::util::Point<double> getStart() const { return start; }
    xoj::util::Point<double> getEnd() const { return end; }
    double getStrokeWidth() const { return strokeWidth; }

private:
    std::vector<xoj::util::Point<double>> shaft;
    xoj::util::Point<double> start{};
    xoj::util::Point<double> end{};
    double strokeWidth = 0.0;
};

/// Silhouette-hugging outline highlight for closed shapes (Rectangle, Diamond, Ellipse, incl. rotated).
class ClosedShapeHoverHighlight final: public HoverHighlight {
public:
    explicit ClosedShapeHoverHighlight(xoj::shape::OutlinePath outline);

    Range bounds(double zoom) const override;
    void paint(cairo_t* cr, double zoom, Color color) const override;
    bool equals(const HoverHighlight& other) const override;

    const xoj::shape::OutlinePath& getOutline() const { return outline; }

private:
    xoj::shape::OutlinePath outline;
};

}  // namespace xoj::view
