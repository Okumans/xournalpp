/*
 * Xournal++
 *
 * Handles input of the Shape tool: drags out a live shape
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>     // for array
#include <memory>    // for unique_ptr, shared_ptr
#include <optional>  // for optional
#include <vector>    // for vector

#include "control/ShapeToolKind.h"  // for ShapeToolKindSpec
#include "model/PageRef.h"          // for PageRef
#include "model/Point.h"            // for Point
#include "model/ShapeGeometry.h"    // for Frame
#include "util/Color.h"             // for Color
#include "util/Point.h"             // for Point
#include "util/Range.h"             // for Range
#include "view/BindHighlight.h"     // for BindHighlight

#include "DrawDirModifiers.h"        // for DrawDirModifiers
#include "InputHandler.h"            // for InputHandler
#include "SnapToGridInputHandler.h"  // for SnapToGridInputHandler

class Control;
class PositionInputData;
class Shape;
struct KeyEvent;

namespace xoj::util {
template <class T>
class DispatchPool;
}

namespace xoj::view {
class OverlayView;
class Repaintable;
class ShapePreviewView;
}  // namespace xoj::view

/// A drag with the Shape tool, in page coordinates (already snapped to the grid if enabled)
struct ShapeDrag {
    xoj::util::Point<double> press, current;
    bool shift = false, alt = false, ctrl = false;
};

namespace xoj::shape {
/// Frame of a closed shape dragged from `press` to `current`. Shift = square/circle; Alt or Ctrl = from the centre
auto placeClosed(const ShapeDrag& drag) -> Frame;
/// End points of a linear shape. Shift = 15° steps (xoj::shape::snapAngleAbout); Alt = from the centre; Ctrl has no
/// effect (reserved: binding)
auto placeLinear(const ShapeDrag& drag) -> std::array<xoj::util::Point<double>, 2>;
}  // namespace xoj::shape

class ShapeToolHandler: public InputHandler {
public:
    ShapeToolHandler(Control* control, const PageRef& page);
    ~ShapeToolHandler() override;

    bool onMotionNotifyEvent(const PositionInputData& pos, double zoom) override;
    bool onKeyPressEvent(const KeyEvent& event) override;
    bool onKeyReleaseEvent(const KeyEvent& event) override;
    void onButtonReleaseEvent(const PositionInputData& pos, double zoom) override;
    void onButtonPressEvent(const PositionInputData& pos, double zoom) override;
    void onButtonDoublePressEvent(const PositionInputData& pos, double zoom) override;
    void onSequenceCancelEvent() override;

    std::unique_ptr<xoj::view::OverlayView> createView(xoj::view::Repaintable* parent) const override;

    /// Seeds the initial hover target id before onButtonPressEvent() so press-time start binding can apply hysteresis.
    void setInitialHoverTarget(std::optional<ShapeId> targetId);

    /// The shape being dragged out; nullptr until the pointer moves, and after cancellation or insertion
    const Shape* getPreview() const;

    /// Target highlights for the linear shape currently being dragged out (empty for closed shapes or unbound drags)
    const std::vector<xoj::view::BindHighlight>& getBindHighlights() const;

    /// Color used to draw binding target highlights (CanvasRole::BindTarget)
    Color getBindHighlightColor() const;

    const std::shared_ptr<xoj::util::DispatchPool<xoj::view::ShapePreviewView>>& getViewPool() const;

private:
    struct Modifiers {
        bool shift = false, alt = false, ctrl = false;
    };

    /// Rebuild the preview from the current point and modifiers, and repaint
    void update(Modifiers mods);
    /// Drop the preview and close the views
    void cancel();
    bool onKeyEvent(const KeyEvent& event, bool pressed);
    /// Smaller shapes (a click, a jitter) are not inserted
    bool isLargeEnough() const;
    Range previewRange() const;

    const ShapeToolKindSpec& kind;
    SnapToGridInputHandler snappingHandler;
    DrawDirModifiers drawDirModifiers;

    /// Press point, may be snapped to the grid; moved by Space (repositioning)
    Point startPoint;
    /// Unsnapped press point, used for binding candidate hit-testing; moved by Space (repositioning)
    Point rawStartPoint;
    /// Latest pointer position, not snapped
    Point currPoint;
    double zoom = 1.0;
    bool repositioning = false;
    bool cancelled = false;
    /// Latched at press: suppresses binding for the start end even if Ctrl is released before the drag ends.
    /// Pressing without Ctrl and holding Ctrl later suppresses only the end being placed.
    bool startBindSuppressed = false;
    std::optional<ShapeId> initialHoverTarget;
    ShapeId startTargetId = 0;
    std::optional<xoj::util::Point<double>> startAnchor;
    ShapeId lockedEndTarget = 0;

    std::unique_ptr<Shape> shape;
    std::vector<xoj::view::BindHighlight> bindHighlights;
    Range lastRange;

    std::shared_ptr<xoj::util::DispatchPool<xoj::view::ShapePreviewView>> viewPool;
};
