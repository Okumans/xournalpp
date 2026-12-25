/*
 * Xournal++
 *
 * What a link looks like on the canvas
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>  // for unique_ptr
#include <vector>  // for vector

#include <cairo.h>        // for cairo_t
#include <pango/pango.h>  // for PangoLayout

#include "util/Color.h"      // for Color
#include "util/Matrix.h"     // for Matrix
#include "util/Point.h"      // for Point
#include "util/Range.h"      // for Range
#include "util/Rectangle.h"  // for Rectangle

class Element;

namespace xoj::view {

enum class LinkState {
    Rest,     ///< a faint mark, painted together with the page
    Hovered,  ///< under the pointer, painted over the page
};

/**
 * The look of one link: a snapshot of its geometry in page coordinates, which does not refer to the element (or the PDF
 * page) it was made from. Sizes that are to stay the same on the screen are divided by the zoom.
 */
class LinkLook {
public:
    /// No look reaches further than this from what it marks, in screen pixels
    static constexpr double MAX_EXTENT_PX = 4.0;

    virtual ~LinkLook() = default;

    /// Covers what is painted in any state
    virtual Range bounds(double zoom) const = 0;
    virtual void paint(cairo_t* cr, double zoom, Color color, LinkState state) const = 0;
    /// Whether the mark at rest lies under the element (a halo) or on it (an underline)
    virtual bool restsBehind() const = 0;
    virtual bool equals(const LinkLook& other) const = 0;
};

/// Like a link on a web page: an underline, and a light tint under the pointer
class UnderlineLook final: public LinkLook {
public:
    /// A line of text. The axes are unit vectors along the text and down its lines: a text box can be rotated.
    struct Line {
        xoj::util::Point<double> origin;
        xoj::util::Point<double> along;
        xoj::util::Point<double> down;
        double width;
        double height;
        bool operator==(const Line&) const = default;
        bool contains(const xoj::util::Point<double>& p) const;
    };

    /// @param rests whether the line is there at rest. Not for a text which is underlined anyway.
    explicit UnderlineLook(std::vector<Line> lines, bool rests = true);

    /// One line that fills a rectangle in the coordinates that `matrix` takes to the page
    static Line line(const xoj::util::Matrix& matrix, const xoj::util::Rectangle<double>& rect);
    static Line line(const xoj::util::Rectangle<double>& rect);
    /// The lines of a text
    static std::vector<Line> linesOf(const xoj::util::Matrix& matrix, PangoLayout* layout);

    Range bounds(double zoom) const override;
    void paint(cairo_t* cr, double zoom, Color color, LinkState state) const override;
    bool restsBehind() const override;
    bool equals(const LinkLook& other) const override;

    const std::vector<Line>& getLines() const { return lines; }

private:
    std::vector<Line> lines;
    bool rests;
};

/// A halo that follows an outline: a stroke, a shape, the border of an image
class OutlineLook final: public LinkLook {
public:
    struct Path {
        std::vector<xoj::util::Point<double>> points;
        bool closed = false;
        bool operator==(const Path&) const = default;
    };

    /// @param lineWidth the width of the line the element itself draws along the paths
    OutlineLook(std::vector<Path> paths, double lineWidth);

    /// The border of a rectangle in the coordinates that `matrix` takes to the page
    static Path border(const xoj::util::Matrix& matrix, const xoj::util::Rectangle<double>& rect);

    Range bounds(double zoom) const override;
    void paint(cairo_t* cr, double zoom, Color color, LinkState state) const override;
    bool restsBehind() const override;
    bool equals(const LinkLook& other) const override;

    const std::vector<Path>& getPaths() const { return paths; }

private:
    std::vector<Path> paths;
    double lineWidth;
};

/// For drawing a page with its links marked, which is done on the canvas only: not in print, export or thumbnails
struct LinkMarks {
    /// The looks of an element with links: its own, and that of its linked words. Possibly none.
    /// @param withText false: the text the element carries is not drawn, so nor are its linked words
    std::vector<std::unique_ptr<LinkLook>> (*looksOf)(const Element& e, bool withText);
    Color color;
    double zoom;
};

}  // namespace xoj::view
