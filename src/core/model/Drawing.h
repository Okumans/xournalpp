/*
 * Xournal++
 *
 * A picture as data: a list of shapes, which C++ paints
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <pango/pango.h>

#include "model/Font.h"  // for XojFont
#include "util/Color.h"  // for Color
#include "util/Point.h"
#include "util/Range.h"
#include "util/Rectangle.h"
#include "util/raii/CairoWrappers.h"
#include "util/raii/GObjectSPtr.h"

class Text;

/// One step of a path, in page points
struct PathStep {
    enum class Type : uint8_t { Move, Line, Curve, Close };

    static PathStep move(double x, double y) { return {Type::Move, {x, y}, {}, {}}; }
    static PathStep line(double x, double y) { return {Type::Line, {x, y}, {}, {}}; }
    /// A cubic Bezier curve with the control points c1 and c2
    static PathStep curve(xoj::util::Point<double> c1, xoj::util::Point<double> c2, double x, double y) {
        return {Type::Curve, {x, y}, c1, c2};
    }
    static PathStep close() { return {Type::Close, {}, {}, {}}; }

    Type type = Type::Move;
    xoj::util::Point<double> to;  ///< not used by Close
    xoj::util::Point<double> c1;  ///< Curve only
    xoj::util::Point<double> c2;  ///< Curve only
};

/**
 * One shape of a Drawing. Which fields count depends on the type, the others are ignored. The rules (fill of open
 * paths, caps and joins, the anchor of a text, units, ...) are written down at Drawing.
 */
struct DrawingItem {
    enum class Type : uint8_t { Path, Ellipse, Text, Image };

    Type type = Type::Path;
    std::vector<PathStep> path;                ///< Path
    xoj::util::Rectangle<double> box;          ///< Ellipse, Text, Image
    std::optional<Color> stroke;               ///< Path, Ellipse
    std::optional<Color> fill;                 ///< Path, Ellipse, and the letters of a Text
    double width = 1;                          ///< of the stroke
    std::string text;                          ///< Text
    XojFont font{"Sans", 12};                  ///< Text
    std::shared_ptr<const std::string> image;  ///< Image: the bytes of a PNG or JPEG file
};

/**
 * A list of shapes, painted by C++ (see view/DrawingView.h). It never changes after it is made, so any thread may read
 * and paint it.
 *
 * Numbers are page points from the top left corner of the page, y downwards. Items are painted in their order, each
 * over the ones before; inside an item first the fill, then the stroke.
 *
 * A path starts with a move. Filled paths follow the non-zero rule, an open part is filled as if it were closed while
 * its stroke stays open. Caps and joins are round, there are no dashes, the stroke is centred on the line. Without
 * stroke and fill a path or ellipse paints nothing.
 *
 * An ellipse is inscribed in `box`. A text has its first line's top left corner at (box.x, box.y); `box.width` > 0
 * wraps the lines there, 0 does not wrap, `box.height` is not used and nothing is cut off; it is painted in `fill`.
 * An image is stretched into `box`, and turned as its EXIF data says. An ellipse or image without width or height
 * paints nothing.
 */
class Drawing {
public:
    /// The limits of make(). Raising one breaks no script, lowering one would
    static constexpr double MAX_COORDINATE = 1e5;  ///< 35 m, far beyond any page, and Cairo's 24.8 fixed point holds it
    static constexpr double MAX_WIDTH = 1000;
    static constexpr double MIN_FONT_SIZE = 0.1;
    static constexpr double MAX_FONT_SIZE = 1000;  ///< Pango counts 1/1024 of a point as int
    static constexpr size_t MAX_ITEMS = 1000;
    static constexpr size_t MAX_PATH_STEPS = 4000;   ///< all paths together: Cairo grows faster than linearly
    static constexpr size_t MAX_TEXT_BYTES = 10000;  ///< all texts together
    static constexpr size_t MAX_FAMILY_BYTES = 200;
    static constexpr size_t MAX_IMAGE_BYTES = size_t{16} << 20;
    static constexpr size_t MAX_IMAGE_PIXELS = size_t{1} << 24;  ///< all images together, unpacked

    /// Why make() gave nothing, for the author of the script. The caller names the item: it knows what it was asked for
    struct Problem {
        std::optional<size_t> item;  ///< Its index; none if it is about the drawing as a whole
        std::string what;
    };

    /**
     * Makes a drawing, or gives nullptr and fills in `problem`. Texts are laid out
     * here; an image is unpacked here unless a drawing which still exists has unpacked the same bytes (the same
     * object) before.
     */
    static std::shared_ptr<const Drawing> make(std::vector<DrawingItem> items, Problem& problem);

    const std::vector<DrawingItem>& items() const { return itemList; }

    /// Everything which is painted, without the anti-aliasing. Invalid if nothing is painted
    const Range& bounds() const { return paintedRange; }

    /// bounds() with room for the anti-aliasing at this zoom: what has to be repainted
    Range repaintBounds(double zoom) const;

    /// The unpacked image of an Image item (nullptr for the others)
    cairo_surface_t* imageOf(size_t index) const;
    /// A number which no other unpacked image of this program has (0 for items without one)
    uint64_t imageIdOf(size_t index) const;

    /// A layout of the words of a Text item, the same at every zoom and on every surface (nullptr for the others)
    xoj::util::GObjectSPtr<PangoLayout> layoutOf(size_t index) const;

    /// An image as it is painted
    struct Unpacked {
        std::shared_ptr<const std::string> bytes;
        xoj::util::CairoSurfaceSPtr surface;
        size_t pixels = 0;
        uint64_t id = 0;
    };

private:
    struct Prepared {
        std::shared_ptr<const ::Text> text;
        std::shared_ptr<const Unpacked> image;
    };

    Drawing(std::vector<DrawingItem> items, std::vector<Prepared> prepared, Range range);

    std::vector<DrawingItem> itemList;
    std::vector<Prepared> prepared;  ///< as long as itemList
    Range paintedRange;
};
