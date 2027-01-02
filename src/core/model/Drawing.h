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
#include <string_view>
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
 * Where the items of a group are: its transform, and what it cuts off. All items of a group share one, so that the
 * groups are not kept as a tree: painting, limits and bounds are a loop over one list.
 */
struct DrawingPlace {
    /// A box in the coordinates of its matrix, outside of which nothing is painted
    struct Clip {
        cairo_matrix_t matrix;
        xoj::util::Rectangle<double> box;
    };
    cairo_matrix_t matrix{1, 0, 0, 1, 0, 0};  ///< From the coordinates of the item to those of the drawing
    std::vector<Clip> clips;                  ///< All of them, the outermost first
    /// A group around it is scaled to nothing: its items are checked as all others, and nothing of them is painted
    bool hidden = false;
};

/// A fill which changes from color to color: along the line from `from` to `to`, or from the centre of a circle
struct DrawingGradient {
    struct Stop {
        double at = 0;  ///< 0 to 1, not before the one in front of it
        Color color;    ///< With its opacity
    };
    bool radial = false;
    xoj::util::Point<double> from;  ///< The centre if radial
    xoj::util::Point<double> to;    ///< not used if radial
    double radius = 0;              ///< radial only
    std::vector<Stop> stops;
};

/// One broken line (or styled piece) of a Text item, with its final place in the item's coordinates
struct DrawingTextLine {
    std::string text;             ///< Letters in reading order, with any trailing space or line break
    double x = 0;                 ///< Left end of the piece (also for right-to-left)
    double y = 0;                 ///< Baseline of the piece
    double width = 0;             ///< Width from first to last letter, without trailing white space
    bool rtl = false;             ///< Paragraph runs from right to left
    std::optional<XojFont> font;  ///< Optional override font for this piece
    std::optional<Color> fill;    ///< Optional override fill color for this piece
};

/**
 * One shape of a Drawing. Which fields count depends on the type, the others are ignored. The rules (fill of open
 * paths, caps and joins, the anchor of a text, units, ...) are written down at Drawing.
 */
struct DrawingItem {
    enum class Type : uint8_t { Path, Ellipse, Text, Image };

    Type type = Type::Path;
    std::vector<PathStep> path;        ///< Path
    xoj::util::Rectangle<double> box;  ///< Ellipse, Text, Image
    std::optional<Color> stroke;       ///< Path, Ellipse
    std::optional<Color> fill;         ///< Path, Ellipse, and the letters of a Text
    double width = 1;                  ///< of the stroke
    std::string text;                  ///< Text (all lines joined after make())
    XojFont font{"Sans", 12};          ///< Text
    /// Text: which point of it is at (box.x, box.y), as parts of its width and height: 0, 0 is the top left corner,
    /// 0.5, 0.5 the centre. Drawing::make() takes it into box.x and box.y and breaks the text into `lines`
    double anchorX = 0;
    double anchorY = 0;
    /// Text: broken lines in final item coordinates. If empty on input to make(), computed from `text`, `box`, `anchor`
    std::vector<DrawingTextLine> lines;
    std::shared_ptr<const DrawingGradient> gradient;  ///< Path, Ellipse: fills it, instead of `fill`
    std::shared_ptr<const DrawingPlace> place;        ///< Of a group; none: the coordinates of the drawing
    std::shared_ptr<const std::string> image;         ///< Image: the bytes of a PNG or JPEG file
    std::string id;                                   ///< Optional id for click / hit-test
};

/**
 * A list of shapes, painted by C++ (see view/DrawingView.h). It never changes after it is made, so any thread may read
 * and paint it.
 *
 * Numbers are page points from the top left corner of the page, y downwards (in an item with a `place`: those of
 * its group). Items are painted in their order, each
 * over the ones before; inside an item first the fill, then the stroke.
 *
 * A path starts with a move. Filled paths follow the non-zero rule, an open part is filled as if it were closed while
 * its stroke stays open. Caps and joins are round, there are no dashes, the stroke is centred on the line. Without
 * stroke and fill a path or ellipse paints nothing.
 *
 * An ellipse is inscribed in `box`. A text has its first line's top left corner at (box.x, box.y), unless it has an
 * anchor; `box.width` > 0 wraps the lines there, 0 does not wrap, `box.height` is not used and nothing is cut off; it
 * is painted in `fill`. The anchor also aligns the lines. To the right of 0 it is measured at the words which are
 * there, not at the width where they break.
 * An image is stretched into `box`, and turned as its EXIF data says. An ellipse or image without width or height
 * paints nothing.
 */
class Drawing {
public:
    /// The limits of make(). Raising one breaks no script, lowering one would
    static constexpr double MAX_COORDINATE = 1e5;  ///< 35 m, far beyond any page, and Cairo's 24.8 fixed point holds it
    static constexpr double MAX_WIDTH = 1000;
    static constexpr double MIN_FONT_SIZE = 0.1;
    /// With the scale of the groups around the text: Cairo goes into an error state for letters of some 65000 pixels
    static constexpr double MAX_FONT_SIZE = 1000;
    static constexpr size_t MAX_TEXT_BYTES = 10000;  ///< all texts together
    static constexpr size_t MAX_GROUP_DEPTH = 8;
    static constexpr size_t MIN_STOPS = 2;
    static constexpr size_t MAX_STOPS = 16;   ///< of a gradient
    static constexpr double MAX_SCALE = 1e6;  ///< of all groups around an item together
    static constexpr double MIN_SCALE = 1e-6;
    static constexpr size_t MAX_FAMILY_BYTES = 200;
    static constexpr size_t MAX_ID_BYTES = 200;
    static constexpr size_t MAX_IMAGE_BYTES = size_t{16} << 20;
    static constexpr size_t MAX_IMAGE_PIXELS = size_t{1} << 24;  ///< all images together, unpacked
    static constexpr size_t NO_LINE_LIMIT = static_cast<size_t>(-1);

    /**
     * How much one drawing may hold of what costs most to paint. It belongs to the place which shows the drawing, not
     * to the kind of an item.
     */
    struct Limits {
        size_t items;
        size_t steps;      ///< of all paths together: Cairo grows faster than linearly
        size_t gradients;  ///< items with a gradient: each pixel of one costs many times that of a color
        size_t textBytes = MAX_TEXT_BYTES;
        size_t textLines = NO_LINE_LIMIT;
        size_t imageBytes = MAX_IMAGE_BYTES;
        size_t imagePixels = MAX_IMAGE_PIXELS;
    };
    /// A preview of a tool is painted on the main thread at every motion of the pointer
    static constexpr Limits PREVIEW_LIMITS{
            1000, 4000, 40, MAX_TEXT_BYTES, NO_LINE_LIMIT, MAX_IMAGE_BYTES, MAX_IMAGE_PIXELS};
    /// An area of a plugin is painted beside the main thread
    static constexpr Limits AREA_LIMITS{
            4000, 20000, 160, MAX_TEXT_BYTES, NO_LINE_LIMIT, MAX_IMAGE_BYTES, MAX_IMAGE_PIXELS};
    /// A stored drawing of a plugin element
    static constexpr Limits ELEMENT_LIMITS{1000, 4000, 40, MAX_TEXT_BYTES, 2000, size_t{1} << 20, size_t{4} << 20};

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
    static std::shared_ptr<const Drawing> make(std::vector<DrawingItem> items, Problem& problem,
                                               const Limits& limits = PREVIEW_LIMITS);

    /**
     * The width and height which these words take, as a text item paints them, without its anchor. `width` > 0 wraps
     * the lines there.
     * @return nullopt and a filled `problem` if they are no words for a text item
     */
    static std::optional<xoj::util::Point<double>> textSize(const std::string& text, const XojFont& font, double width,
                                                            std::string& problem);

    const std::vector<DrawingItem>& items() const { return itemList; }

    /// Everything which is painted, without the anti-aliasing. Invalid if nothing is painted
    const Range& bounds() const { return paintedRange; }

    /// bounds() with room for the anti-aliasing at this zoom: what has to be repainted
    Range repaintBounds(double zoom) const;

    /// The unpacked image of an Image item (nullptr for the others)
    cairo_surface_t* imageOf(size_t index) const;
    /// A number which no other unpacked image of this program has (0 for items without one)
    uint64_t imageIdOf(size_t index) const;

    /// Trailing Unicode white space removed from a text line (keeps leading white space)
    static std::string_view trimLineEnd(std::string_view text);

    /// A PangoContext for laying out Drawing text lines without hinted metrics, using the thread's shipped font map
    static xoj::util::GObjectSPtr<PangoContext> createTextContext();

    /// Lays out one trimmed line alone, without a width, in the given base direction (not auto-detected)
    static xoj::util::GObjectSPtr<PangoLayout> layoutLine(std::string_view trimmed, const XojFont& font, bool rtl,
                                                          PangoContext* context = nullptr);

    /// An image as it is painted
    struct Unpacked {
        std::shared_ptr<const std::string> bytes;
        xoj::util::CairoSurfaceSPtr surface;
        size_t pixels = 0;
        uint64_t id = 0;
    };

private:
    struct Prepared {
        std::shared_ptr<const Unpacked> image;
    };

    Drawing(std::vector<DrawingItem> items, std::vector<Prepared> prepared, Range range);

    std::vector<DrawingItem> itemList;
    std::vector<Prepared> prepared;  ///< as long as itemList
    Range paintedRange;
};
