#include "ShapeToolHandler.h"

#include <algorithm>  // for max
#include <cmath>      // for abs
#include <memory>     // for make_unique, make_shared
#include <optional>   // for optional
#include <utility>    // for move
#include <vector>     // for vector

#include <gdk/gdk.h>         // for GDK_ALT_MASK, GDK_CONTROL_MASK, GDK_SHIFT_MASK
#include <gdk/gdkkeysyms.h>  // for GDK_KEY_Escape, ...

#include "control/Control.h"                     // for Control
#include "control/ToolHandler.h"                 // for ToolHandler
#include "control/interaction/BindCandidate.h"   // for BindCandidate, findBindCandidate
#include "control/settings/CanvasColors.h"       // for CanvasRole
#include "control/settings/Settings.h"           // for Settings
#include "gui/XournalppCursor.h"                 // for XournalppCursor
#include "gui/inputdevices/InputEvents.h"        // for KeyEvent
#include "gui/inputdevices/PositionInputData.h"  // for PositionInputData
#include "model/AngleSnap.h"                     // for snapAngleAbout
#include "model/Document.h"                      // for Document
#include "model/Layer.h"                         // for Layer
#include "model/Shape.h"                         // for Shape
#include "model/ShapeBinding.h"                  // for boundPoint
#include "model/ShapeTypes.h"                    // for isClosedKind, ShapeEnd
#include "model/XojPage.h"                       // for XojPage
#include "undo/InsertUndoAction.h"               // for InsertUndoAction
#include "undo/UndoRedoHandler.h"                // for UndoRedoHandler
#include "util/Assert.h"                         // for xoj_assert
#include "util/DispatchPool.h"                   // for DispatchPool
#include "view/overlays/ShapePreviewView.h"      // for ShapePreviewView

using P = xoj::util::Point<double>;

namespace {
/// Shapes smaller than this (page units) are not inserted
constexpr double MIN_SHAPE_SIZE = 1.0;

auto toUtil(const Point& p) -> P { return {p.x, p.y}; }
}  // namespace

auto xoj::shape::placeClosed(const ShapeDrag& d) -> Frame {
    double width = d.current.x - d.press.x;
    double height = d.current.y - d.press.y;
    if (d.shift) {
        const double side = std::max(std::abs(width), std::abs(height));
        width = width < 0 ? -side : side;
        height = height < 0 ? -side : side;
    }
    Frame f;
    if (d.alt || d.ctrl) {
        f.centre = d.press;
        f.width = 2 * std::abs(width);
        f.height = 2 * std::abs(height);
    } else {
        f.centre = {d.press.x + width / 2, d.press.y + height / 2};
        f.width = std::abs(width);
        f.height = std::abs(height);
    }
    return f;
}

auto xoj::shape::placeLinear(const ShapeDrag& d) -> std::array<P, 2> {
    P end = d.current;
    if (d.shift) {
        end = xoj::shape::snapAngleAbout(d.press, d.current);  // 15 degrees steps, as when dragging an end later
    }
    // Ctrl is reserved for "don't bind" (later phase) and has no effect on placement
    const P start = d.alt ? d.press * 2.0 - end : d.press;
    return {start, end};
}

ShapeToolHandler::ShapeToolHandler(Control* control, const PageRef& page):
        InputHandler(control, page),
        kind(getShapeToolKindSpec(control->getToolHandler()->getShapeKind())),
        snappingHandler(control->getSettings()),
        viewPool(std::make_shared<xoj::util::DispatchPool<xoj::view::ShapePreviewView>>()) {
    snappingHandler.setPageRef(page);
}

ShapeToolHandler::~ShapeToolHandler() = default;

void ShapeToolHandler::setInitialHoverTarget(std::optional<ShapeId> targetId) { this->initialHoverTarget = targetId; }

void ShapeToolHandler::onButtonPressEvent(const PositionInputData& pos, double zoom) {
    xoj_assert(this->viewPool->empty());
    this->zoom = zoom;
    this->cancelled = false;
    this->repositioning = false;
    this->startBindSuppressed = pos.isControlDown();
    this->rawStartPoint = Point(pos.x / zoom, pos.y / zoom);
    this->startPoint = snappingHandler.snapToGrid(this->rawStartPoint, false);
    this->currPoint = this->rawStartPoint;
    this->startTargetId = 0;
    this->startAnchor.reset();
    this->lockedEndTarget = 0;
    this->shape.reset();
    this->bindHighlights.clear();
    this->lastRange = Range();

    if (!isClosedKind(kind.shape) && !this->startBindSuppressed) {
        if (const Layer* layer = page->getSelectedLayer()) {
            const auto startCand = xoj::interaction::findBindCandidate(
                    *layer, this->rawStartPoint.x, this->rawStartPoint.y, this->zoom, nullptr, 0,
                    toUtil(this->rawStartPoint), this->initialHoverTarget.value_or(0));
            if (startCand) {
                this->startTargetId = startCand->targetId;
                this->startAnchor = startCand->anchor;
                this->bindHighlights.push_back(
                        xoj::view::BindHighlight::fromCandidate(*startCand->target, startCand->landing));
                this->lastRange = previewRange();
            }
        }
    }
    this->initialHoverTarget.reset();
}

void ShapeToolHandler::onButtonDoublePressEvent(const PositionInputData&, double) {
    // nothing to do
}

auto ShapeToolHandler::onMotionNotifyEvent(const PositionInputData& pos, double zoom) -> bool {
    if (this->cancelled) {
        return true;
    }
    this->zoom = zoom;
    const Point newPoint(pos.x / zoom, pos.y / zoom);
    if (!validMotion(newPoint, this->currPoint)) {
        return true;
    }
    if (this->repositioning) {
        const double dx = newPoint.x - this->currPoint.x;
        const double dy = newPoint.y - this->currPoint.y;
        this->startPoint.x += dx;
        this->startPoint.y += dy;
        this->rawStartPoint.x += dx;
        this->rawStartPoint.y += dy;
        if (!isClosedKind(kind.shape) && !this->startBindSuppressed) {
            if (const Layer* layer = page->getSelectedLayer()) {
                const auto startCand = xoj::interaction::findBindCandidate(*layer, this->rawStartPoint.x,
                                                                           this->rawStartPoint.y, this->zoom, nullptr,
                                                                           0, toUtil(newPoint), this->startTargetId);
                if (startCand) {
                    this->startTargetId = startCand->targetId;
                    this->startAnchor = startCand->anchor;
                } else {
                    this->startTargetId = 0;
                    this->startAnchor.reset();
                }
            }
        }
    }
    this->currPoint = newPoint;
    update({pos.isShiftDown(), pos.isAltDown(), pos.isControlDown()});
    return true;
}

void ShapeToolHandler::update(Modifiers mods) {
    ShapeDrag drag{toUtil(this->startPoint), {}, mods.shift, mods.alt, mods.ctrl};

    if (isClosedKind(kind.shape)) {
        drag.current = toUtil(snappingHandler.snapToGrid(this->currPoint, false));
        // Closed shapes: Alt and Ctrl both draw from the centre
        drag.alt = mods.alt || mods.ctrl;
        drag.ctrl = false;
        if (control->getSettings()->getDrawDirModsEnabled()) {
            const double lockRadius = control->getSettings()->getDrawDirModsRadius() / this->zoom;
            const auto toggles =
                    drawDirModifiers.update(drag.current.x - drag.press.x, drag.current.y - drag.press.y, lockRadius);
            drag.shift = drag.shift != toggles.shift;
            drag.alt = drag.alt != toggles.control;
            if (toggles.state == DrawDirModifiers::State::Following) {
                control->getCursor()->activateDrawDirCursor(true, drag.shift, drag.alt);
            } else if (toggles.state == DrawDirModifiers::State::JustLocked) {
                control->getCursor()->activateDrawDirCursor(false);
            }
        }
        const auto frame = xoj::shape::placeClosed(drag);
        if (this->shape) {
            this->shape->setFrame(frame);
        } else {
            ToolHandler* h = control->getToolHandler();
            this->shape = Shape::makeClosed(kind.shape, frame, h->getColor(), h->currentShapeStyle());
        }
    } else {
        this->bindHighlights.clear();
        Layer* layer = page->getSelectedLayer();

        const Element* startTargetEl = nullptr;
        std::optional<xoj::shape::BindTargetGeometry> startGeom;
        if (!this->startBindSuppressed && layer && this->startTargetId != 0) {
            startTargetEl = xoj::shape::LayerBindingTargets(*layer).find(this->startTargetId);
            if (startTargetEl) {
                startGeom = xoj::shape::bindTargetGeometry(*startTargetEl);
                if (!startGeom) {
                    startTargetEl = nullptr;
                }
            }
        }
        const ShapeId activeStartId = startTargetEl ? this->startTargetId : 0;

        std::optional<xoj::interaction::BindCandidate> endCand;
        if (!mods.ctrl && layer) {
            const P adjForEnd = startGeom ? startGeom->centre : toUtil(this->startPoint);
            endCand = xoj::interaction::findBindCandidate(*layer, this->currPoint.x, this->currPoint.y, this->zoom,
                                                          nullptr, activeStartId, adjForEnd, this->lockedEndTarget);
        }
        this->lockedEndTarget = endCand ? endCand->targetId : 0;

        P startPt;
        P endPt;
        if (startTargetEl && endCand) {
            startPt = this->startAnchor ? xoj::shape::anchoredBoundPoint(*startTargetEl, *this->startAnchor) :
                                          xoj::shape::boundPoint(*startTargetEl, endCand->targetCentre, {1, 0});
            endPt = endCand->landing;
        } else if (startTargetEl) {
            // Grid snapping applies only to the unbound end; Shift snaps about the anchored start point (or the
            // bound target's centre when dynamic) so the resulting arrow angle is a true 15° multiple.
            drag.current = toUtil(snappingHandler.snap(this->currPoint, this->startPoint, false));
            if (this->startAnchor) {
                startPt = xoj::shape::anchoredBoundPoint(*startTargetEl, *this->startAnchor);
                endPt = drag.shift ? xoj::shape::snapAngleAbout(startPt, drag.current) : drag.current;
            } else {
                const P startCentre = startGeom->centre;
                endPt = drag.shift ? xoj::shape::snapAngleAbout(startCentre, drag.current) : drag.current;
                startPt = xoj::shape::boundPoint(*startTargetEl, endPt);
            }
        } else if (endCand) {
            startPt = toUtil(this->startPoint);
            endPt = endCand->landing;
        } else {
            drag.current = toUtil(snappingHandler.snap(this->currPoint, this->startPoint, false));
            const auto ends = xoj::shape::placeLinear(drag);
            startPt = ends[0];
            endPt = ends[1];
        }

        if (startTargetEl) {
            this->bindHighlights.push_back(xoj::view::BindHighlight::fromCandidate(*startTargetEl, startPt));
        }
        if (endCand) {
            this->bindHighlights.push_back(xoj::view::BindHighlight::fromCandidate(*endCand->target, endPt));
        }

        std::vector<P> pts{startPt, endPt};
        if (this->shape) {
            this->shape->setPoints(std::move(pts));
        } else {
            ToolHandler* h = control->getToolHandler();
            this->shape = Shape::makeLinear(kind.shape, std::move(pts), h->getColor(), h->currentShapeStyle());
        }
        // Clear both ends before setting so target swaps on Space never hit setBinding()'s same-target assert.
        this->shape->setBinding(ShapeEnd::Start, {});
        this->shape->setBinding(ShapeEnd::End, {});
        if (startTargetEl) {
            this->shape->setBinding(ShapeEnd::Start, {activeStartId, this->startAnchor});
        }
        if (endCand) {
            this->shape->setBinding(ShapeEnd::End, {endCand->targetId, endCand->anchor});
        }
    }

    const Range rg = previewRange();
    viewPool->dispatch(xoj::view::ShapePreviewView::FLAG_DIRTY_REGION, rg.unite(this->lastRange));
    this->lastRange = rg;
}

auto ShapeToolHandler::previewRange() const -> Range {
    Range rg;
    if (this->shape) {
        rg = Range(this->shape->getBoundingBox());
        // Line joins of thin outlines may overshoot the bounding box slightly
        rg.addPadding(this->shape->getStyle().width);
    }
    for (const auto& h: this->bindHighlights) {
        rg = rg.unite(h.bounds(this->zoom));
    }
    return rg;
}

void ShapeToolHandler::cancel() {
    const Range rg = this->lastRange;
    this->shape.reset();
    this->bindHighlights.clear();
    this->lastRange = Range();
    this->startTargetId = 0;
    this->startAnchor.reset();
    this->lockedEndTarget = 0;
    this->initialHoverTarget.reset();
    this->viewPool->dispatchAndClear(xoj::view::ShapePreviewView::FINALIZATION_REQUEST, rg);
}

auto ShapeToolHandler::isLargeEnough() const -> bool {
    if (!this->shape) {
        return false;
    }
    if (this->shape->isClosed()) {
        const auto& f = this->shape->getFrame();
        return f.width >= MIN_SHAPE_SIZE || f.height >= MIN_SHAPE_SIZE;
    }
    return this->rawStartPoint.lineLengthTo(this->currPoint) >= MIN_SHAPE_SIZE;
}

void ShapeToolHandler::onButtonReleaseEvent(const PositionInputData& pos, double zoom) {
    control->getCursor()->activateDrawDirCursor(false);  // in case released within the draw direction lock radius

    const Point releasePt(pos.x / zoom, pos.y / zoom);
    const bool releaseJitter = this->shape && !isClosedKind(kind.shape) && this->lockedEndTarget != 0 &&
                               releasePt.lineLengthTo(this->currPoint) * zoom < 4.0;
    if (!releaseJitter) {
        this->onMotionNotifyEvent(pos, zoom);
    } else {
        this->zoom = zoom;
    }
    if (!this->cancelled && !isClosedKind(kind.shape) && this->shape) {
        // Re-apply release modifiers (e.g. Ctrl pressed/released without pointer motion)
        update({pos.isShiftDown(), pos.isAltDown(), pos.isControlDown()});
    }
    if (this->cancelled || !isLargeEnough()) {
        cancel();
        return;
    }

    // Blit the preview to the page buffer and close the views; the inserted shape then replaces it
    this->bindHighlights.clear();
    this->viewPool->dispatchAndClear(xoj::view::ShapePreviewView::FINALIZATION_REQUEST, this->lastRange);

    Layer* layer = page->getSelectedLayer();
    auto* ptr = this->shape.get();
    control->getUndoRedoHandler()->addUndoAction(std::make_unique<InsertUndoAction>(page, layer, ptr));

    Document* doc = control->getDocument();
    doc->lock();
    layer->addElement(std::move(this->shape));
    doc->unlock();
    page->fireElementChanged(ptr);

    this->lastRange = Range();
    control->getCursor()->updateCursor();
}

void ShapeToolHandler::onSequenceCancelEvent() {
    this->cancelled = true;
    this->repositioning = false;
    cancel();
    control->getCursor()->activateDrawDirCursor(false);
}

auto ShapeToolHandler::onKeyEvent(const KeyEvent& event, bool pressed) -> bool {
    if (event.keyval == GDK_KEY_Escape && pressed) {
        this->cancelled = true;
        cancel();
        control->getCursor()->activateDrawDirCursor(false);
        control->getCursor()->updateCursor();
        return true;
    }
    if (event.keyval == GDK_KEY_space) {
        this->repositioning = pressed;
        return true;
    }
    if (this->cancelled) {
        return true;
    }
    // event.state holds the modifiers BEFORE this event
    Modifiers mods{(event.state & GDK_SHIFT_MASK) != 0, (event.state & GDK_ALT_MASK) != 0,
                   (event.state & GDK_CONTROL_MASK) != 0};
    if (event.keyval == GDK_KEY_Shift_L || event.keyval == GDK_KEY_Shift_R) {
        mods.shift = pressed;
    } else if (event.keyval == GDK_KEY_Control_L || event.keyval == GDK_KEY_Control_R) {
        mods.ctrl = pressed;
    } else if (event.keyval == GDK_KEY_Alt_L || event.keyval == GDK_KEY_Alt_R) {
        mods.alt = pressed;
    } else {
        return false;
    }
    update(mods);
    return true;
}

auto ShapeToolHandler::onKeyPressEvent(const KeyEvent& event) -> bool { return onKeyEvent(event, true); }

auto ShapeToolHandler::onKeyReleaseEvent(const KeyEvent& event) -> bool { return onKeyEvent(event, false); }

auto ShapeToolHandler::getPreview() const -> const Shape* { return this->shape.get(); }

auto ShapeToolHandler::getBindHighlights() const -> const std::vector<xoj::view::BindHighlight>& {
    return this->bindHighlights;
}

auto ShapeToolHandler::getBindHighlightColor() const -> Color {
    return control->getSettings()->getCanvasColor(CanvasRole::BindTarget);
}

auto ShapeToolHandler::createView(xoj::view::Repaintable* parent) const -> std::unique_ptr<xoj::view::OverlayView> {
    return std::make_unique<xoj::view::ShapePreviewView>(this, parent);
}

auto ShapeToolHandler::getViewPool() const
        -> const std::shared_ptr<xoj::util::DispatchPool<xoj::view::ShapePreviewView>>& {
    return viewPool;
}
