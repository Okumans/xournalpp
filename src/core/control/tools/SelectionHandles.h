/*
 * Xournal++
 *
 * Geometry of the controls drawn around an edit selection (resize handles, rotate handle, delete button).
 * One layout function per selection look is the single source for painting, hit testing and the repaint bounds, so
 * they cannot drift apart: computeLayout for the Frame look, computeHandlesLayout for the Handles look (whose element
 * handles come from the element's interaction and are painted by role with paintHandleDot).
 * Adding a handle kind = one entry in SelectionHandles::computeLayout (+ its painting style).
 *
 * All values are in view pixels of the unrotated selection frame: visual sizes are constant at any zoom.
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstdint>  // for uint8_t
#include <limits>
#include <vector>

#include <cairo.h>  // for cairo_t

#include "control/tools/CursorSelectionType.h"

typedef struct _GdkRGBA GdkRGBA;

namespace xoj::interaction {
enum class HandleRole : std::uint8_t;
}  // namespace xoj::interaction

namespace SelectionHandles {

/// Axis aligned rectangle (x, y = top left)
struct Box {
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;

    [[nodiscard]] bool contains(double px, double py) const { return x <= px && px <= x + w && y <= py && py <= y + h; }
};

/// How a handle is painted
enum class Shape {
    Square,  ///< rounded square (corner resize handles)
    Pill,    ///< rounded bar aligned with its edge (side resize handles)
    Circle,  ///< rotate and delete
};

/// What a handle does, painting picks its look from it
enum class Role { Resize, Rotate, Delete };

/// The visual constants, in view pixels
namespace Metrics {
constexpr double CORNER_SIZE = 8;     ///< corner handle: square side
constexpr double CORNER_RADIUS = 2;   ///< corner handle: rounded corners
constexpr double PILL_LENGTH = 12;    ///< side handle: length along its edge
constexpr double PILL_THICKNESS = 5;  ///< side handle: thickness
constexpr double PILL_GAP = 4;        ///< side handles are hidden if they would be closer than this to a corner handle
constexpr double ROTATE_DIAMETER = 10;
constexpr double ROTATE_STEM = 18;  ///< length of the stem between the top edge and the rotate handle
constexpr double DELETE_DIAMETER = 16;
/// Center of the delete button, diagonally off the top corner (each axis): close enough to read as part of the
/// selection, far enough that its hit area leaves the corner handle itself grabbable
constexpr double DELETE_OFFSET = 16;
constexpr double MIN_HIT_SIZE = 20;  ///< rotate and delete hit areas are at least this big
constexpr double HANDLE_STROKE = 1.5;
constexpr double ENDPOINT_DIAMETER = 16;        ///< element handle dot of an end or a point
constexpr double ENDPOINT_HOVER_DIAMETER = 18;  ///< ... under the pointer
constexpr double ENDPOINT_DRAG_DIAMETER = 20;   ///< ... while it is dragged
constexpr double DRAG_HALO_DIAMETER = 28;       ///< translucent disc around the dot being dragged, wider than a pointer
constexpr double MIDPOINT_DIAMETER = 11;        ///< element handle dot in the middle of a segment
constexpr double MIDPOINT_HOVER_DIAMETER = 12;  ///< ... under the pointer
constexpr double DOT_RING = 2;                  ///< ring of an element handle dot
constexpr double DRAG_HALO_ALPHA = 0.25;
constexpr double BOX_STROKE = 1;
/// Breathing space around everything that is drawn, for repainting
constexpr double PAINT_MARGIN = 4;
}  // namespace Metrics

struct Handle {
    CursorSelectionType type = CURSOR_SELECTION_NONE;
    Role role = Role::Resize;
    Shape shape = Shape::Square;
    /// Visual extent (the pill of a left/right handle is tall, of a top/bottom handle wide)
    Box visual;
    /// Pointer area, never smaller than the visual extent
    Box hit;
    /// Not painted (side handle on a short edge); its hit area still works so the edge stays grabbable
    bool visible = true;
};

struct Layout {
    /// The selection box, normalized (w, h >= 0)
    Box box;
    /// Highest hit priority first. Hit areas of different handles do not overlap, except the long side areas which
    /// the corner handles precede.
    std::vector<Handle> handles;
    /// Where the stem of the rotate handle starts (top edge middle) and ends (the handle's near side)
    double stemX = 0;
    double stemFromY = 0;
    double stemToY = 0;
    /// Everything drawn or grabbable, incl. PAINT_MARGIN
    Box extent;

    [[nodiscard]] const Handle* find(CursorSelectionType type) const;
    /// @return the handle type under (x, y); CURSOR_SELECTION_NONE if no handle (callers fall back to MOVE / NONE)
    [[nodiscard]] CursorSelectionType hitTest(double x, double y) const;
};

/**
 * @param x1, y1, x2, y2 Corners as the selection stores them (x1 may be right of x2 after a mirror): the corner
 *                       handle types follow these, not the screen position
 * @param hitSize        Size of the resize hit areas (the user's button size setting)
 * @param viewWidth      Right limit: the delete button moves to the top left corner if it would not fit on the right
 */
Layout computeLayout(double x1, double y1, double x2, double y2, double hitSize,
                     double viewWidth = std::numeric_limits<double>::infinity());

/**
 * The layout of the Handles look: the delete button only, no resize or rotate handles. The box is not painted; the
 * extent also covers the element handle dots (and the halo of a dragged one) that lie inside the box. Same
 * parameters as computeLayout.
 */
Layout computeHandlesLayout(double x1, double y1, double x2, double y2, double hitSize,
                            double viewWidth = std::numeric_limits<double>::infinity());

/// How a handle dot is drawn
enum class DotState : std::uint8_t { Normal, Hovered, Dragged };

/// Diameter of the dot of an element handle with this role in this state, in view pixels
double handleDotDiameter(xoj::interaction::HandleRole role, DotState state = DotState::Normal);

/// Paints the dot of an element handle centred on (cx, cy) in view pixels: a white face with a `accent` ring; the
/// hovered one is filled with the accent, the dragged one is bigger still and has a translucent accent halo around it
void paintHandleDot(cairo_t* cr, double cx, double cy, xoj::interaction::HandleRole role, DotState state,
                    const GdkRGBA& accent);

}  // namespace SelectionHandles
