#include "ShapeInteraction.h"

#include <cmath>    // for atan2, cos, hypot, isfinite, round, sin
#include <memory>   // for make_unique, unique_ptr
#include <utility>  // for move
#include <vector>   // for vector

#include "control/Control.h"                       // for Control
#include "control/ToolEnums.h"                     // for TOOL_SMART_SELECT
#include "control/tools/SnapToGridInputHandler.h"  // for SnapToGridInputHandler
#include "gui/PageView.h"                          // for XojPageView
#include "gui/XournalView.h"                       // for XournalView
#include "model/Layer.h"                           // for Layer
#include "model/Point.h"                           // for Point
#include "model/Shape.h"                           // for Shape
#include "model/ShapeHitTest.h"                    // for hitTest
#include "undo/ShapeGeometryUndoAction.h"          // for ShapeGeometryUndoAction
#include "util/Assert.h"                           // for xoj_assert
#include "util/Range.h"                            // for Range
#include "util/i18n.h"                             // for _

namespace xoj::interaction {

xoj::util::Point<double> snapAngleAbout(xoj::util::Point<double> anchor, xoj::util::Point<double> p, double step) {
    const double dx = p.x - anchor.x;
    const double dy = p.y - anchor.y;
    const double length = std::hypot(dx, dy);
    if (!(length > 0.0) || !(step > 0.0)) {
        return p;
    }
    const double angle = std::round(std::atan2(dy, dx) / step) * step;
    return {anchor.x + length * std::cos(angle), anchor.y + length * std::sin(angle)};
}

namespace {
/// Ends the selection (which may free the shape) and opens the label editor on the shape, found again on the page
/// by its address and id.
bool editLabel(const Shape& shape, const ActivateContext& ctx) {
    XojPageView& view = ctx.view;
    const Element* identity = &shape;
    const ShapeId id = shape.getId();
    if (ctx.tool == TOOL_SMART_SELECT) {
        // The second press started a Smart Select gesture (maybe moving the selection): end it first
        view.cancelSmartSelect();
    }
    view.getXournal()->clearSelection();
    // `shape` may be gone from here on
    return view.startShapeLabel(identity, id, ctx.x, ctx.y);
}

/// Dragging one end of a line or arrow. Edits the shape in place; the shape is not on the page while it is selected,
/// so the page shows nothing of it until the selection hands it back.
class EndpointDrag final: public HandleDrag {
public:
    EndpointDrag(Shape& shape, std::size_t index, const HandleDragContext& ctx):
            shape(shape),
            index(index),
            page(ctx.page),
            layer(ctx.layer),
            zoom(ctx.zoom),
            snapping(ctx.control.getSettings()),
            before(shape.getGeometry()),
            start(before.points[index]),
            last(start) {
        snapping.setPageRef(ctx.page);
        covered = extent();
    }

    Range move(double x, double y, DragModifiers mods) override {
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return {};
        }
        last = {x, y};
        moved = true;
        return place(mods);
    }

    HandleDragResult finish(DragModifiers mods) override {
        if (!moved) {
            return {nullptr, covered};  // a click on the dot: nothing to do, nothing to undo
        }
        place(mods);  // the modifiers of the release, on the last position
        const ShapeGeometry after = shape.getGeometry();
        const auto& end = after.points[index];
        if (std::hypot(end.x - start.x, end.y - start.y) * zoom < MIN_DRAG_PX || after == before) {
            shape.setGeometry(before);  // less than a pixel: not a drag
            covered = covered.unite(extent());
            return {nullptr, covered};
        }
        auto undo = std::make_unique<ShapeGeometryUndoAction>(page, &layer, _("Move end point"));
        undo->add(&shape, before, after);
        return {std::move(undo), covered};
    }

    Range cancel() override {
        shape.setGeometry(before);
        covered = covered.unite(extent());
        return covered;
    }

private:
    /// A drag shorter than this, in screen pixels, is a click
    static constexpr double MIN_DRAG_PX = 1.0;

    Range extent() const {
        Range rg(shape.getBoundingBox());
        // Line joins and heads of thin outlines may overshoot the bounding box slightly
        rg.addPadding(shape.getStyle().width);
        return rg;
    }

    /// Puts the dragged end where the pointer is, snapped, and returns the range to repaint
    Range place(DragModifiers mods) {
        auto pts = before.points;
        const auto& anchor = pts[index == 0 ? 1 : index - 1];
        // As when the shape was drawn: the angle snap of the settings, then the grid
        const Point snapped = snapping.snap(Point(last.x, last.y), Point(anchor.x, anchor.y), false);
        xoj::util::Point<double> end{snapped.x, snapped.y};
        if (mods.shift) {
            end = snapAngleAbout(anchor, end);
        }
        pts[index] = end;
        shape.setPoints(std::move(pts));

        const Range now = extent();
        const Range rg = covered.unite(now);
        covered = rg;
        return rg;
    }

    Shape& shape;
    const std::size_t index;
    PageRef page;
    Layer& layer;
    const double zoom;
    SnapToGridInputHandler snapping;
    /// The shape at press; the other points never change during the drag
    const ShapeGeometry before;
    const xoj::util::Point<double> start;
    xoj::util::Point<double> last;
    bool moved = false;
    /// Everything the shape covered since press
    Range covered;
};
}  // namespace

Hit ClosedShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

bool ClosedShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

Hit LinearShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    // The line is cut around its label: the label's text is an Outline hit of its own (see xoj::shape::hitTest)
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose);
}

bool LinearShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

SelectionLook LinearShapeInteraction::selectionLook(const Element&) const { return SelectionLook::Handles; }

std::vector<ElementHandle> LinearShapeInteraction::handles(const Element& e) const {
    const auto& pts = static_cast<const Shape&>(e).getPoints();
    if (pts.size() < 2) {
        return {};
    }
    return {{HandleRole::Endpoint, 0, pts.front()}, {HandleRole::Endpoint, pts.size() - 1, pts.back()}};
}

std::unique_ptr<HandleDrag> LinearShapeInteraction::beginHandleDrag(Element& e, const ElementHandle& h,
                                                                    const HandleDragContext& ctx) const {
    auto& shape = static_cast<Shape&>(e);
    if (h.role != HandleRole::Endpoint || h.index >= shape.getPoints().size() || shape.getPoints().size() < 2) {
        return nullptr;
    }
    return std::make_unique<EndpointDrag>(shape, h.index, ctx);
}

}  // namespace xoj::interaction
