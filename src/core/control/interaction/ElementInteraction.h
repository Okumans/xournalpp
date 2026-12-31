/*
 * Xournal++
 *
 * Per-element behaviour of the select tools: what counts as a click on an element, what a double-click on it does,
 * and how a selection made of this one element looks and is grabbed (its selection look, its handles, and what
 * dragging a handle does). Each element type, and each ShapeKind, has one implementation, resolved by
 * interactionFor(). A new behaviour is a new implementation, never a type switch at a call site.
 *
 * An implementation only answers for its own element. The policy across elements (which layers, nearest Outline hit
 * wins, an opaque fill hides what lies behind it, Interior only as a fallback) lives in one place: pickAt() (PickAt.h).
 *
 * No GTK: callers that paint or own the selection (EditSelection) do so from what these methods return.
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>   // for size_t
#include <cstdint>   // for uint8_t
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <vector>    // for vector

#include <cairo.h>  // for cairo_t

#include "model/PageRef.h"      // for PageRef
#include "model/ShapeTypes.h"   // for ShapeKind
#include "undo/UndoAction.h"    // for UndoActionPtr
#include "util/Point.h"         // for Point
#include "util/Range.h"         // for Range
#include "view/LinkedWords.h"   // for LinkedWords

#include "HitResult.h"  // for Hit, HitKind, HitPurpose

class Control;
class Element;
class Layer;
class XojPageView;
struct PositionInputData;

namespace xoj::view {
class LinkLook;
}

namespace xoj::interaction {

/// Hit radius of the classic rule (strokes, text, images), in page coordinates, for a click or a drag.
constexpr double CLASSIC_PICK_RADIUS = 0.5;
/// Hit radius of the classic rule for a double-click on an element that is already selected.
constexpr double CLASSIC_ACTIVATE_RADIUS = 5.0;

struct HitContext {
    double zoom;
    HitPurpose purpose = HitPurpose::Pick;
    /// Snap radius for HitPurpose::Bind, in screen pixels (divided by zoom).
    double bindSnapPx = BIND_SNAP_PX;
};

/// A double-click with a select tool and no modifiers. Lives on the caller's stack for the duration of one
/// activate() call; implementations must not keep any of its references.
struct ActivateContext {
    XojPageView& view;
    const PositionInputData& pos;
    /// The press in page coordinates
    double x;
    double y;
};

/// How a selection made of this one element is drawn and grabbed. A multi-selection is always Frame.
enum class SelectionLook {
    Frame,    ///< the box, resize handles and rotate handle
    Handles,  ///< the element's handles(); no box, no resize or rotate handles
};

/// What a handle stands for. Painting and pick ranking go by role (see pickAt and SelectionHandles::paintHandleDot).
enum class HandleRole : std::uint8_t {
    Endpoint,  ///< first or last point of a linear shape
    Point,     ///< reserved: a bend point (phase 5)
    Midpoint,  ///< reserved: the middle of a segment, dragging it inserts a point (phase 5)
};

/// One grab point of an element, as handles() lists it
struct ElementHandle {
    HandleRole role = HandleRole::Endpoint;
    /// Point index (Endpoint, Point) or segment index (Midpoint)
    std::size_t index = 0;
    /// Page coordinates
    xoj::util::Point<double> pos;
};

/// The modifiers held during a handle drag
struct DragModifiers {
    bool shift = false;
    bool alt = false;
    bool ctrl = false;
};

/// What a handle drag may use. Lives as long as the gesture.
struct HandleDragContext {
    Control& control;
    XojPageView& view;
    PageRef page;
    Layer& layer;
    double zoom;
};

/// How a handle gesture ended
struct HandleDragResult {
    /// The undo step of the gesture, or nullptr when it changed nothing (a drag of less than a pixel, or one that came
    /// back where it started: the element is then exactly as it was at press)
    UndoActionPtr undo;
    /// Page range to repaint: everything the gesture touched, wherever the element ended up (also when it reverted)
    Range repaint;
};

/// One handle gesture on one element, created on press by beginHandleDrag().
///
/// Lifetime: a drag never outlives its gesture. It is created on press and ends in exactly one of finish() (the
/// release) or cancel() (Escape, a cancelled sequence, or anything that takes the element away mid-gesture: the
/// selection being cleared or deleted, undo or redo, a tool change, the page going away). EditSelection owns it and
/// calls cancel() before it lets go of it, and no HandleDrag is kept after the selection that created it. If the
/// element is taken off its layer, the drag is destroyed without either. Between press and the end, move() is called
/// for every pointer motion.
///
/// The element is on its layer, where others read it (a render job, an autosave). So the drag works on a copy, which
/// the selection paints instead, and only finish() changes the element, with the document locked.
class HandleDrag {
public:
    HandleDrag() = default;
    HandleDrag(const HandleDrag&) = delete;
    HandleDrag& operator=(const HandleDrag&) = delete;
    virtual ~HandleDrag() = default;

    /// The element as the drag shows it: the same object during the whole drag
    virtual const Element& shown() const = 0;

    /// Moves the handle to (x, y) in page coordinates. Returns the page range to repaint (old and new extent).
    virtual Range move(double x, double y, DragModifiers mods) = 0;
    /// Ends the gesture at the release. The document must not be locked. `mods` are the modifiers held at the release,
    /// applied to the last pointer position first (releasing Shift before the button gives the free position, holding
    /// Ctrl at the release suppresses binding), so the result does not depend on whether a motion event came after the
    /// key change. Returns the undo action (if anything changed) and the range to repaint.
    virtual HandleDragResult finish(DragModifiers mods) = 0;
    /// Gives up. Returns the page range to repaint.
    virtual Range cancel() = 0;
    /// Extra feedback over the page while dragging, in page coordinates scaled by `zoom`. Default: nothing.
    virtual void paintFeedback(cairo_t* cr, double zoom) const;
    /// Page-coordinate bounds of what paintFeedback() draws. Empty when there is nothing to draw.
    virtual Range feedbackBounds() const;
    /// The handle currently being dragged (e.g. a newly inserted bend point during a midpoint drag).
    /// When std::nullopt, callers highlight the originally pressed handle.
    virtual std::optional<ElementHandle> activeHandle() const;
};

/// What the eraser does with an element it touches
enum class EraserEffect : std::uint8_t {
    None,
    Cut,   ///< Takes away what is under it, or the whole if it is set to delete strokes. For Stroke only
    Whole  ///< Takes it away whole, however it is set
};

/// A level line, from left to right
struct Underline {
    double left;
    double right;
    double y;
};

class ElementInteraction {
public:
    ElementInteraction() = default;
    ElementInteraction(const ElementInteraction&) = delete;
    ElementInteraction& operator=(const ElementInteraction&) = delete;
    virtual ~ElementInteraction() = default;

    /// Click/press hit at (x, y) in page coordinates.
    /// Each implementation picks its own radius for ctx.purpose; Interior is only ever returned for Activate.
    /// Default: intersectsArea + distanceTo < CLASSIC_PICK_RADIUS (CLASSIC_ACTIVATE_RADIUS) gives an Outline hit;
    /// to Bind, hitTestBindTarget() with the whole interior.
    virtual Hit hitTest(const Element& e, double x, double y, const HitContext& ctx) const;

    /// Double-click with a select tool on an element hit by the caller. Default: does nothing.
    /// The returned bool (true = handled) is advisory: the caller has nothing else to try and ignores it.
    /// Ending the selection (e.g. to open an editor) may free `e`: do not touch it after that.
    virtual bool activate(const Element& e, const ActivateContext& ctx) const;

    /// How `e` looks when it is a link: at rest and under the pointer. Also called by the threads that render, under
    /// the document lock. May be null, for an element that is not visible. Default: a halo around its selection bounds.
    virtual std::unique_ptr<xoj::view::LinkLook> linkLook(const Element& e) const;

    /// The words of `e` that are links of their own, with or without a link on `e` itself. Called as linkLook() is.
    /// Default: none.
    virtual std::vector<xoj::view::LinkedWords> linkedWords(const Element& e) const;

    /// The line that `e` draws under words of the PDF in the background, if it is one (as the bar for selected PDF text
    /// makes them). A link on it is one on these words: see xoj::pdf::wordsAbove(). Default: none.
    virtual std::optional<Underline> underline(const Element& e) const;

    /// Default: None, the eraser passes over it.
    virtual EraserEffect eraserEffect(const Element& e) const;

    /// Whether an eraser which reaches `halfSize` far from (x, y) in every direction touches `e`. Asked only if it has
    /// an effect and reaches its bounding box. Default: the distance to `e`.
    virtual bool eraserTouches(const Element& e, double x, double y, double halfSize) const;

    /// How a selection made of `e` alone looks. Default: Frame.
    virtual SelectionLook selectionLook(const Element& e) const;

    /// The handles of `e`, in page coordinates, for the Handles look. Default: none.
    virtual std::vector<ElementHandle> handles(const Element& e) const;

    /// Starts dragging handle `h` of `e` (one of handles(e)). Default: nullptr, the handle cannot be dragged.
    virtual std::unique_ptr<HandleDrag> beginHandleDrag(Element& e, const ElementHandle& h,
                                                        const HandleDragContext& ctx) const;

    /// Removes handle `h` of `e` (e.g. a bend point of a linear shape). The document must not be locked. Default: does
    /// nothing ({nullptr, {}}).
    virtual HandleDragResult removeHandle(Element& e, const ElementHandle& h, const HandleDragContext& ctx) const;
};

/// Shared HitPurpose::Bind implementation for rectangular bind targets.
/// When `wholeInterior` is true (the default, e.g. Text and TexImage), any point inside the padded outline binds with
/// distance 0. When false (Image), only points within bindSnapPx of the outline bind (border-band binding like closed
/// shapes).
Hit hitTestBindTarget(const Element& e, double x, double y, const HitContext& ctx, bool wholeInterior);

/// The interaction for this element. Never null; the instances live for the whole program.
/// ELEMENT_SHAPE resolves through interactionFor(ShapeKind).
const ElementInteraction& interactionFor(const Element& e);

/// The interaction for a shape of this kind: one table entry per ShapeKind. Never null.
const ElementInteraction& interactionFor(ShapeKind kind);

}  // namespace xoj::interaction
