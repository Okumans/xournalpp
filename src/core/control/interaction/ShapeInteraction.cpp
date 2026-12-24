#include "ShapeInteraction.h"

#include <cmath>     // for hypot, isfinite
#include <cstddef>   // for size_t
#include <memory>    // for make_unique, unique_ptr
#include <optional>  // for optional
#include <utility>   // for move
#include <vector>    // for vector

#include "control/Control.h"                       // for Control
#include "control/ToolEnums.h"                     // for TOOL_SMART_SELECT
#include "control/settings/CanvasColors.h"         // for CanvasRole
#include "control/settings/Settings.h"             // for Settings
#include "control/tools/SnapToGridInputHandler.h"  // for SnapToGridInputHandler
#include "gui/PageView.h"                          // for XojPageView
#include "gui/XournalView.h"                       // for XournalView
#include "model/Layer.h"                           // for Layer
#include "model/Point.h"                           // for Point
#include "model/Shape.h"                           // for Shape
#include "model/ShapeBinding.h"                    // for LayerBindingTargets, boundPoint, reroute
#include "model/ShapeGeometry.h"                   // for catmullRomSegments, cubicBezierMidpoint
#include "model/ShapeHitTest.h"                    // for hitTest
#include "undo/ShapeGeometryUndoAction.h"          // for ShapeGeometryUndoAction
#include "util/Color.h"                            // for Color
#include "util/Range.h"                            // for Range
#include "util/i18n.h"                             // for _
#include "view/BindHighlight.h"                    // for BindHighlight, paintBindHighlight
#include "view/LinkLook.h"                         // for OutlineLook

#include "BindCandidate.h"  // for BindCandidate, findBindCandidate

namespace xoj::interaction {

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
            bindColor(ctx.control.getSettings()->getCanvasColor(CanvasRole::BindTarget)),
            snapping(ctx.control.getSettings()),
            before(shape.getGeometry()),
            start(before.points[index]),
            last(start),
            lockedTarget(
                    before.bindings[static_cast<std::size_t>(index == 0 ? ShapeEnd::Start : ShapeEnd::End)].target) {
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
        if (highlight) {
            covered = covered.unite(highlight->bounds(zoom));
            highlight.reset();
        }
        const ShapeGeometry after = shape.getGeometry();
        const auto& end = after.points[index];
        if (std::hypot(end.x - start.x, end.y - start.y) * zoom < MIN_DRAG_PX || after == before) {
            shape.setGeometry(before);  // less than a pixel: not a drag
            covered = covered.unite(extent());
            return {nullptr, covered};
        }
        auto undo = std::make_unique<ShapeGeometryUndoAction>(page, _("Move end point"));
        undo->add(&shape, before, after);
        return {std::move(undo), covered};
    }

    Range cancel() override {
        if (highlight) {
            covered = covered.unite(highlight->bounds(zoom));
            highlight.reset();
        }
        shape.setGeometry(before);
        covered = covered.unite(extent());
        return covered;
    }

    void paintFeedback(cairo_t* cr, double zoom) const override {
        if (!highlight) {
            return;
        }
        cairo_save(cr);
        cairo_scale(cr, zoom, zoom);
        xoj::view::paintBindHighlight(cr, *highlight, zoom, bindColor);
        cairo_restore(cr);
    }

    Range feedbackBounds() const override { return highlight ? highlight->bounds(zoom) : Range{}; }

private:
    /// A drag shorter than this, in screen pixels, is a click
    static constexpr double MIN_DRAG_PX = 1.0;

    Range extent() const {
        Range rg(shape.getBoundingBox());
        // Line joins and heads of thin outlines may overshoot the bounding box slightly
        rg.addPadding(shape.getStyle().width);
        return rg;
    }

    /// Puts the dragged end where the pointer is, snapped or bound, and returns the range to repaint
    Range place(DragModifiers mods) {
        auto pts = before.points;
        const std::size_t otherIndex = index == 0 ? 1 : index - 1;
        const auto& anchor = pts[otherIndex];
        const ShapeEnd thisEnd = index == 0 ? ShapeEnd::Start : ShapeEnd::End;
        const ShapeEnd otherEnd = index == 0 ? ShapeEnd::End : ShapeEnd::Start;
        const ShapeId otherTarget = before.bindings[static_cast<std::size_t>(otherEnd)].target;
        const bool twoPoint = pts.size() == 2;
        const Element* otherTargetEl =
                (twoPoint && otherTarget != 0) ? xoj::shape::LayerBindingTargets(layer).find(otherTarget) : nullptr;
        const auto otherGeom = otherTargetEl ? xoj::shape::bindTargetGeometry(*otherTargetEl) : std::nullopt;
        const xoj::util::Point<double> adjacent = otherGeom ? otherGeom->centre : anchor;

        std::optional<BindCandidate> cand;
        if (!mods.ctrl) {
            cand = findBindCandidate(layer, last.x, last.y, zoom, &shape, twoPoint ? otherTarget : 0, adjacent,
                                     lockedTarget);
        }
        lockedTarget = cand ? cand->targetId : 0;

        if (highlight) {
            covered = covered.unite(highlight->bounds(zoom));
        }

        const auto& otherAnchor = before.bindings[static_cast<std::size_t>(otherEnd)].anchor;
        if (cand) {
            pts[index] = cand->landing;
            if (otherGeom) {
                const xoj::util::Point<double> fallback =
                        index == 0 ? xoj::util::Point<double>{-1, 0} : xoj::util::Point<double>{1, 0};
                pts[otherIndex] = otherAnchor ? xoj::shape::anchoredBoundPoint(*otherTargetEl, *otherAnchor) :
                                                xoj::shape::boundPoint(*otherTargetEl, cand->targetCentre, fallback);
            }
            shape.setPoints(std::move(pts));
            shape.setBinding(thisEnd, {cand->targetId, cand->anchor});
            highlight = xoj::view::BindHighlight::fromCandidate(*cand->target, cand->landing);
            covered = covered.unite(highlight->bounds(zoom));
        } else {
            highlight.reset();
            // Grid snapping applies only when unbound; Shift snaps the angle about the bound anchor (when anchored),
            // bound target's centre, or the opposite point
            const Point snapped = snapping.snap(Point(last.x, last.y), Point(anchor.x, anchor.y), false);
            xoj::util::Point<double> end{snapped.x, snapped.y};
            if (mods.shift) {
                const xoj::util::Point<double> snapOrigin =
                        (otherGeom && otherAnchor) ? xoj::shape::anchoredBoundPoint(*otherTargetEl, *otherAnchor) :
                                                     adjacent;
                end = snapAngleAbout(snapOrigin, end);
            }
            pts[index] = end;
            if (otherGeom) {
                const xoj::util::Point<double> fallback =
                        index == 0 ? xoj::util::Point<double>{-1, 0} : xoj::util::Point<double>{1, 0};
                pts[otherIndex] = otherAnchor ? xoj::shape::anchoredBoundPoint(*otherTargetEl, *otherAnchor) :
                                                xoj::shape::boundPoint(*otherTargetEl, end, fallback);
            }
            shape.setPoints(std::move(pts));
            shape.setBinding(thisEnd, {});
        }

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
    const Color bindColor;
    SnapToGridInputHandler snapping;
    /// The shape at press; the other points never change during the drag (except a bound opposite end re-aiming)
    const ShapeGeometry before;
    const xoj::util::Point<double> start;
    xoj::util::Point<double> last;
    ShapeId lockedTarget = 0;
    bool moved = false;
    std::optional<xoj::view::BindHighlight> highlight;
    /// Everything the shape and highlight covered since press
    Range covered;
};

/// Dragging an interior bend point (0 < index < n - 1) of a linear shape. Re-aims bound ends live as the bend moves.
class BendPointDrag final: public HandleDrag {
public:
    BendPointDrag(Shape& shape, std::size_t index, const HandleDragContext& ctx):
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
            return {nullptr, covered};
        }
        place(mods);
        const ShapeGeometry after = shape.getGeometry();
        if (std::hypot(last.x - start.x, last.y - start.y) * zoom < MIN_DRAG_PX || after == before) {
            shape.setGeometry(before);
            covered = covered.unite(extent());
            return {nullptr, covered};
        }
        auto undo = std::make_unique<ShapeGeometryUndoAction>(page, _("Move bend point"));
        undo->add(&shape, before, after);
        return {std::move(undo), covered};
    }

    Range cancel() override {
        shape.setGeometry(before);
        covered = covered.unite(extent());
        return covered;
    }

private:
    static constexpr double MIN_DRAG_PX = 1.0;

    Range extent() const {
        Range rg(shape.getBoundingBox());
        rg.addPadding(shape.getStyle().width);
        return rg;
    }

    Range place(DragModifiers mods) {
        auto pts = before.points;
        const Point snapped = snapping.snapToGrid(Point(last.x, last.y), mods.alt);
        pts[index] = {snapped.x, snapped.y};
        shape.setPoints(std::move(pts));
        xoj::shape::reroute(shape, xoj::shape::LayerBindingTargets(layer));
        const Range rg = covered.unite(extent());
        covered = rg;
        return rg;
    }

    Shape& shape;
    const std::size_t index;
    PageRef page;
    Layer& layer;
    const double zoom;
    SnapToGridInputHandler snapping;
    const ShapeGeometry before;
    const xoj::util::Point<double> start;
    xoj::util::Point<double> last;
    bool moved = false;
    Range covered;
};

/// Dragging a segment midpoint inserts a new bend point at segIndex + 1. Reverts cleanly on click (< 1 px) or cancel.
class MidpointInsertDrag final: public HandleDrag {
public:
    MidpointInsertDrag(Shape& shape, std::size_t segIndex, xoj::util::Point<double> startPos,
                       const HandleDragContext& ctx):
            shape(shape),
            segIndex(segIndex),
            page(ctx.page),
            layer(ctx.layer),
            zoom(ctx.zoom),
            snapping(ctx.control.getSettings()),
            before(shape.getGeometry()),
            start(startPos),
            last(startPos),
            activePos(startPos) {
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
            return {nullptr, covered};
        }
        place(mods);
        const ShapeGeometry after = shape.getGeometry();
        if (std::hypot(last.x - start.x, last.y - start.y) * zoom < MIN_DRAG_PX || after == before) {
            shape.setGeometry(before);
            covered = covered.unite(extent());
            return {nullptr, covered};
        }
        auto undo = std::make_unique<ShapeGeometryUndoAction>(page, _("Insert bend point"));
        undo->add(&shape, before, after);
        return {std::move(undo), covered};
    }

    Range cancel() override {
        shape.setGeometry(before);
        covered = covered.unite(extent());
        return covered;
    }

    std::optional<ElementHandle> activeHandle() const override {
        if (!moved) {
            return std::nullopt;
        }
        return ElementHandle{HandleRole::Point, segIndex + 1, activePos};
    }

private:
    static constexpr double MIN_DRAG_PX = 1.0;

    Range extent() const {
        Range rg(shape.getBoundingBox());
        rg.addPadding(shape.getStyle().width);
        return rg;
    }

    Range place(DragModifiers mods) {
        auto pts = before.points;
        const Point snapped = snapping.snapToGrid(Point(last.x, last.y), mods.alt);
        pts.insert(pts.begin() + static_cast<std::ptrdiff_t>(segIndex + 1), {snapped.x, snapped.y});
        shape.setPoints(std::move(pts));
        xoj::shape::reroute(shape, xoj::shape::LayerBindingTargets(layer));
        activePos = shape.getPoints()[segIndex + 1];
        const Range rg = covered.unite(extent());
        covered = rg;
        return rg;
    }

    Shape& shape;
    const std::size_t segIndex;
    PageRef page;
    Layer& layer;
    const double zoom;
    SnapToGridInputHandler snapping;
    const ShapeGeometry before;
    const xoj::util::Point<double> start;
    xoj::util::Point<double> last;
    xoj::util::Point<double> activePos;
    bool moved = false;
    Range covered;
};

/// Along the body and the heads; an invisible shape has no look
std::unique_ptr<xoj::view::LinkLook> outlineLook(const Shape& s) {
    const auto outline = s.getOutline();
    if (s.getStyle().opacity <= 0.0 || !outline) {
        return nullptr;
    }
    std::vector<xoj::view::OutlineLook::Path> paths;
    paths.reserve(outline->size());
    for (const auto& path: *outline) {
        paths.push_back({path.pts, path.closed});
    }
    return std::make_unique<xoj::view::OutlineLook>(std::move(paths), s.getStyle().width);
}

std::vector<xoj::view::LinkedWords> linkedWordsOfLabel(const Shape& s) {
    const Text* label = s.getLabel();
    return label && !s.isLabelInEditing() ? xoj::view::linkedWordsOf(*label) : std::vector<xoj::view::LinkedWords>();
}
}  // namespace

Hit ClosedShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose, ctx.bindSnapPx);
}

std::unique_ptr<xoj::view::LinkLook> ClosedShapeInteraction::linkLook(const Element& e) const {
    return outlineLook(static_cast<const Shape&>(e));
}

std::unique_ptr<xoj::view::LinkLook> LinearShapeInteraction::linkLook(const Element& e) const {
    return outlineLook(static_cast<const Shape&>(e));
}

std::vector<xoj::view::LinkedWords> ClosedShapeInteraction::linkedWords(const Element& e) const {
    return linkedWordsOfLabel(static_cast<const Shape&>(e));
}

std::vector<xoj::view::LinkedWords> LinearShapeInteraction::linkedWords(const Element& e) const {
    return linkedWordsOfLabel(static_cast<const Shape&>(e));
}

bool ClosedShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

Hit LinearShapeInteraction::hitTest(const Element& e, double x, double y, const HitContext& ctx) const {
    // The line is cut around its label: the label's text is an Outline hit of its own (see xoj::shape::hitTest)
    return xoj::shape::hitTest(static_cast<const Shape&>(e), x, y, ctx.zoom, ctx.purpose, ctx.bindSnapPx);
}

bool LinearShapeInteraction::activate(const Element& e, const ActivateContext& ctx) const {
    return editLabel(static_cast<const Shape&>(e), ctx);
}

SelectionLook LinearShapeInteraction::selectionLook(const Element&) const { return SelectionLook::Handles; }

std::vector<ElementHandle> LinearShapeInteraction::handles(const Element& e) const {
    const auto& shape = static_cast<const Shape&>(e);
    const auto& pts = shape.getPoints();
    const std::size_t n = pts.size();
    if (n < 2) {
        return {};
    }
    std::vector<ElementHandle> out;
    out.reserve(n + (n - 1));
    out.push_back({HandleRole::Endpoint, 0, pts.front()});
    for (std::size_t i = 1; i + 1 < n; ++i) {
        out.push_back({HandleRole::Point, i, pts[i]});
    }
    out.push_back({HandleRole::Endpoint, n - 1, pts.back()});

    const bool curved = shape.getStyle().pathMode == PathMode::Curved && n >= 3;
    const auto segs = curved ? xoj::shape::catmullRomSegments(pts) : std::vector<xoj::shape::CubicBezier>{};
    for (std::size_t seg = 0; seg + 1 < n; ++seg) {
        const xoj::util::Point<double> mid = (curved && seg < segs.size()) ?
                                                     xoj::shape::cubicBezierMidpoint(segs[seg]) :
                                                     xoj::util::Point<double>{(pts[seg].x + pts[seg + 1].x) * 0.5,
                                                                              (pts[seg].y + pts[seg + 1].y) * 0.5};
        out.push_back({HandleRole::Midpoint, seg, mid});
    }
    return out;
}

std::unique_ptr<HandleDrag> LinearShapeInteraction::beginHandleDrag(Element& e, const ElementHandle& h,
                                                                    const HandleDragContext& ctx) const {
    auto& shape = static_cast<Shape&>(e);
    const auto& pts = shape.getPoints();
    if (pts.size() < 2) {
        return nullptr;
    }
    switch (h.role) {
        case HandleRole::Endpoint:
            if (h.index >= pts.size()) {
                return nullptr;
            }
            return std::make_unique<EndpointDrag>(shape, h.index, ctx);
        case HandleRole::Point:
            if (h.index == 0 || h.index >= pts.size() - 1) {
                return nullptr;
            }
            return std::make_unique<BendPointDrag>(shape, h.index, ctx);
        case HandleRole::Midpoint:
            if (h.index >= pts.size() - 1) {
                return nullptr;
            }
            return std::make_unique<MidpointInsertDrag>(shape, h.index, h.pos, ctx);
    }
    return nullptr;
}

HandleDragResult LinearShapeInteraction::removeHandle(Element& e, const ElementHandle& h,
                                                      const HandleDragContext& ctx) const {
    auto& shape = static_cast<Shape&>(e);
    auto pts = shape.getPoints();
    if (h.role != HandleRole::Point || h.index == 0 || h.index >= pts.size() - 1) {
        return {nullptr, {}};
    }
    const ShapeGeometry before = shape.getGeometry();
    Range repaint(shape.getBoundingBox());
    repaint.addPadding(shape.getStyle().width);

    pts.erase(pts.begin() + static_cast<std::ptrdiff_t>(h.index));
    shape.setPoints(std::move(pts));
    // Self-binding guard: a 2-point linear shape cannot bind both ends to the same target
    if (shape.getPoints().size() == 2) {
        const ShapeId startTarget = shape.getBinding(ShapeEnd::Start).target;
        const ShapeId endTarget = shape.getBinding(ShapeEnd::End).target;
        if (startTarget != 0 && startTarget == endTarget) {
            shape.setBinding(ShapeEnd::End, {});
        }
    }
    xoj::shape::reroute(shape, xoj::shape::LayerBindingTargets(ctx.layer));

    Range afterBounds(shape.getBoundingBox());
    afterBounds.addPadding(shape.getStyle().width);
    repaint = repaint.unite(afterBounds);

    const ShapeGeometry after = shape.getGeometry();
    auto undo = std::make_unique<ShapeGeometryUndoAction>(ctx.page, _("Remove bend point"));
    undo->add(&shape, before, after);
    return {std::move(undo), repaint};
}

}  // namespace xoj::interaction
