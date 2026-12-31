#include "EditSelection.h"

#include <algorithm>  // for all_of, min, max, stable_sort
#include <cmath>      // for abs, cos, sin, cop...
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits
#include <memory>     // for make_unique, __sha...
#include <numbers>    // for pi
#include <numeric>    // for reduce
#include <optional>   // for optional
#include <shared_mutex>  // for shared_lock
#include <span>       // for span
#include <string>     // for string
#include <tuple>      // for ignore
#include <unordered_map>
#include <utility>
#include <vector>  // for vector

#include <gdk/gdk.h>  // for gdk_cairo_set_sour...
#include <gdk/gdkkeysyms.h>

#include "control/Control.h"                         // for Control
#include "control/ToolHandler.h"                     // for ToolHandler
#include "control/canvastool/CanvasTool.h"
#include "control/interaction/ElementInteraction.h"  // for interactionFor, SelectionLook, ElementHandle
#include "control/interaction/PickAt.h"              // for pickAt, HandleSet, PickLayer
#include "control/settings/Settings.h"               // for Settings
#include "control/stylebar/StyleBarModel.h"          // for StyleEdit, StyleApplyContext
#include "control/tools/BindingFollower.h"           // for BindingFollower
#include "control/tools/CursorSelectionType.h"       // for CURSOR_SELECTION_NONE
#include "control/tools/SelectionTransform.h"        // for clampScaleForLabels
#include "control/tools/SnapToGridInputHandler.h"    // for SnapToGridInputHan...
#include "control/zoom/ZoomControl.h"                // for ZoomControl
#include "gui/Layout.h"                              // for Layout
#include "gui/PageView.h"                            // for XojPageView
#include "gui/XournalView.h"                         // for XournalView
#include "gui/XournalppCursor.h"                     // for XournalppCursor
#include "gui/inputdevices/InputEvents.h"
#include "model/Document.h"  // for Document
#include "model/DocumentWrite.h"  // for DocumentWrite
#include "model/Element.h"   // for Element::Index
#include "model/ElementInsertionPosition.h"
#include "model/Layer.h"                          // for Layer
#include "model/LineStyle.h"                      // for LineStyle
#include "model/Point.h"                          // for Point
#include "model/Shape.h"                          // for Shape
#include "model/ShapeBinding.h"                   // for rerouteBindings, LayerBindingTargets
#include "model/XojPage.h"                        // for XojPage
#include "undo/EditRecorder.h"                    // for EditRecorder
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler
#include "util/Range.h"                           // for Range
#include "util/Util.h"                            // for cairo_set_dash_from_vector
#include "util/glib_casts.h"                      // for wrap_v
#include "util/i18n.h"                            // for _
#include "util/safe_casts.h"                      // for ceil_cast, floor_cast
#include "util/serializing/InputStreamException.h"  // for InputStreamException
#include "util/serializing/ObjectInputStream.h"   // for ObjectInputStream
#include "util/serializing/ObjectOutputStream.h"  // for ObjectOutputStream

#include "EditSelectionContents.h"  // for EditSelectionConte...

class XojFont;

using std::vector;
using xoj::util::Rectangle;

/// Smallest can scale down to, in pixels.
constexpr size_t MINPIXSIZE = 5;

/// Number of times to trigger edge pan timer per second
constexpr unsigned int PAN_TIMER_RATE = 30;

namespace {
/// @return Bounds and SnappingBounds
auto computeBoxes(const std::vector<SelectedElement>& elts) -> std::pair<Range, Range> {
    Range bounds;
    Range snappingBounds;
    for (const auto& [e, _]: elts) {
        bounds = bounds.unite(Range(e->getSelectionBounds()));
        snappingBounds = snappingBounds.unite(Range(e->getSnappedBounds()));
    }
    return {bounds, snappingBounds};
}

/// The elements of `wanted` which are on the layer, bottom first
auto findOnLayer(Layer& layer, const std::unordered_map<const Element*, Element::Index>& wanted)
        -> std::vector<SelectedElement> {
    constexpr auto ON_TOP = std::numeric_limits<Element::Index>::max();
    std::vector<SelectedElement> found;
    found.reserve(wanted.size());
    Element::Index pos = 0;
    for (const auto& e: layer.getElements()) {
        if (const auto it = wanted.find(e.get()); it != wanted.end()) {
            found.push_back({e.get(), it->second == ON_TOP ? ON_TOP : pos});
        }
        ++pos;
    }
    return found;
}

auto createFrom(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view,
                const std::vector<SelectedElement>& elts) -> std::unique_ptr<EditSelection> {
    if (elts.empty()) {
        return nullptr;
    }
    auto [bounds, snappingBounds] = computeBoxes(elts);
    return std::make_unique<EditSelection>(ctrl, elts, page, layer, view, bounds, snappingBounds);
}
}  // namespace

namespace SelectionFactory {
auto createFromElementsOnLayer(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view,
                               const InsertionOrderRef& elts) -> std::unique_ptr<EditSelection> {
    std::unordered_map<const Element*, Element::Index> wanted;
    wanted.reserve(elts.size());
    for (const auto& [e, pos]: elts) {
        wanted.emplace(e, pos);
    }
    const auto found = [&] {
        std::shared_lock lock(*ctrl->getDocument());
        return findOnLayer(*layer, wanted);
    }();
    return createFrom(ctrl, page, layer, view, found);
}

auto createFromElementOnLayer(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view, const Element* e,
                              Element::Index pos) -> std::unique_ptr<EditSelection> {
    return createFromElementsOnLayer(ctrl, page, layer, view, {InsertionPositionRef(e, pos)});
}

auto createFromElementOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, const Element* e,
                                    Element::Index pos) -> std::unique_ptr<EditSelection> {
    return createFromElementOnLayer(ctrl, page, page->getSelectedLayer(), view, e, pos);
}

auto createFromElementsOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, InsertionOrderRef elts)
        -> std::unique_ptr<EditSelection> {
    return createFromElementsOnLayer(ctrl, page, page->getSelectedLayer(), view, elts);
}

auto addElementsFromActiveLayer(Control* ctrl, EditSelection* base, const InsertionOrderRef& elts)
        -> std::unique_ptr<EditSelection> {
    base->cancelDrag();
    std::unordered_map<const Element*, Element::Index> wanted;
    // Where the old ones go on other pages does not change
    for (const auto& [e, home]: base->getSelectedElements()) {
        wanted.emplace(e, home);
    }
    auto homes = wanted;
    for (const auto& [e, pos]: elts) {
        wanted.emplace(e, pos);
    }
    auto found = [&] {
        std::shared_lock lock(*ctrl->getDocument());
        return findOnLayer(*base->getSourceLayer(), wanted);
    }();
    for (auto& [e, home]: found) {
        if (const auto it = homes.find(e); it != homes.end()) {
            home = it->second;
        }
    }
    return createFrom(ctrl, base->getSourcePage(), base->getSourceLayer(), base->getView(), found);
}
};  // namespace SelectionFactory

/// The frame of a selection around elements with these bounds: a little padding to keep the outline close to the
/// object, and thin dimensions expanded enough to keep the resize handles apart
static auto frameAround(const Range& bounds, double minExtent) -> Rectangle<double> {
    constexpr double PADDING = 1.;
    const double width = std::max(bounds.getWidth() + 2 * PADDING, minExtent);
    const double height = std::max(bounds.getHeight() + 2 * PADDING, minExtent);
    return {bounds.minX - (width - bounds.getWidth()) / 2., bounds.minY - (height - bounds.getHeight()) / 2., width,
            height};
}

static int getBtnWidth(Control* c) {
    return std::max(10, round_cast<int>(c->getZoomControl()->getZoom100Value() * Util::DPI_NORMALIZATION_FACTOR / 8));
}

EditSelection::EditSelection(Control* ctrl, const std::vector<SelectedElement>& elts, const PageRef& page, Layer* layer,
                             XojPageView* view, const Range& bounds, const Range& snappingBounds):
        snappedBounds(snappingBounds),
        btnWidth(getBtnWidth(ctrl)),
        view(view),
        undo(ctrl->getUndoRedoHandler()),
        snappingHandler(ctrl->getSettings()) {
    snappingHandler.setPageRef(page);
    const Rectangle<double> frame = frameAround(bounds, 2. * this->btnWidth / view->getXournal()->getZoom());
    x = frame.x;
    y = frame.y;
    width = frame.width;
    height = frame.height;

    this->contents = std::make_unique<EditSelectionContents>(this->getRect(), this->snappedBounds, page, layer, view);
    this->contents->setOnElementsGone([this] { this->elementsGone(); });
    this->contents->setElements(elts);

    cairo_matrix_init_identity(&this->cmatrix);
    this->view->getXournal()->getCursor()->setRotationAngle(0);
    this->view->getXournal()->getCursor()->setMirror(false);
}


EditSelection::EditSelection(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view):
        snappedBounds(Rectangle<double>{}),
        btnWidth(getBtnWidth(ctrl)),
        contents(std::make_unique<EditSelectionContents>(Rectangle<double>(), Rectangle<double>(), page, layer, view)),
        view(view),
        undo(ctrl->getUndoRedoHandler()),
        snappingHandler(ctrl->getSettings()) {
    snappingHandler.setPageRef(page);
    this->contents->setOnElementsGone([this] { this->elementsGone(); });
}

EditSelection::~EditSelection() {
    this->cancelDrag();
    this->edgePanHandler.cancel();
    this->endHandler.cancel();
}

void EditSelection::elementsGone() {
    // The document is locked, by whoever takes the elements away
    this->handleDrag.reset();  // it works on a copy
    if (this->follower) {
        this->areaOfFollowers = this->follower->restore();
        this->follower.reset();
    }
    if (this->dragStart) {
        this->view = this->dragStart->view;
        this->setFrame(this->dragStart->frame);
        this->dragStart.reset();
    }
    this->mouseDownType = CURSOR_SELECTION_NONE;
    this->pressedHandle.reset();
    this->hoveredHandle = CURSOR_SELECTION_NONE;
    this->hoveredElementHandle.reset();
    this->setEdgePan(false);
    if (!this->endHandler) {
        this->endHandler =
                g_idle_add_full(G_PRIORITY_HIGH, xoj::util::wrap_v<EditSelection::endWithoutElements>, this, nullptr);
    }
}

bool EditSelection::endWithoutElements(EditSelection* self) {
    self->endHandler.consume();
    if (auto* xournal = self->view->getXournal(); xournal->getSelection() == self) {
        xournal->clearSelection();
    }
    return false;
}

void EditSelection::takeElementsOff(EditRecorder& edit) {
    this->cancelDrag();
    this->contents->takeElementsOff(edit);
}

void EditSelection::moveToLayer(EditRecorder& edit, Layer* target) {
    this->cancelDrag();
    this->contents->moveToLayer(edit, target);
}

auto EditSelection::getHiddenElements(const PageRef& page) const -> xoj::view::HiddenElementsPtr {
    return page == this->contents->getSourcePage() ? this->contents->getHiddenElements() : nullptr;
}

auto EditSelection::getArea() const -> Range {
    // The elements may not fit the frame: scaling can make them grow (a shape regrows to fit its label)
    return this->contents->getFrame().extent().unite(this->contents->getArea()).unite(this->areaOfFollowers);
}

auto EditSelection::getFrame() const -> SelectionFrame {
    return {this->getRect(), this->snappedBounds, this->rotation};
}

void EditSelection::setFrame(const SelectionFrame& frame) {
    this->x = frame.bounds.x;
    this->y = frame.bounds.y;
    this->width = frame.bounds.width;
    this->height = frame.bounds.height;
    this->snappedBounds = frame.snapped;
    this->rotation = frame.rotation;
    this->updateMatrix();
}

auto EditSelection::getReleasedFrame() const -> const SelectionFrame& { return this->contents->getFrame(); }

auto EditSelection::copyAsShown(const Element& e) const -> ElementPtr {
    return this->contents->copyAsShown(e, this->getFrame());
}

/**
 * get the X coordinate relative to the provided view (getView())
 * in document coordinates
 */
auto EditSelection::getXOnView() const -> double { return this->x; }

/**
 * get the Y coordinate relative to the provided view (getView())
 * in document coordinates
 */
auto EditSelection::getYOnView() const -> double { return this->y; }

/**
 * get the width in document coordinates (multiple with zoom)
 */
auto EditSelection::getWidth() const -> double { return this->width; }

/**
 * get the height in document coordinates (multiple with zoom)
 */
auto EditSelection::getHeight() const -> double { return this->height; }

/**
 * get the bounding rectangle in document coordinates (multiple with zoom)
 */
auto EditSelection::getRect() const -> Rectangle<double> {
    return Rectangle<double>{this->x, this->y, this->width, this->height};
}

/**
 * gets the minimal bounding box containing all elements of the selection used for e.g. grid snapping
 */
auto EditSelection::getSnappedBounds() const -> Rectangle<double> { return Rectangle<double>{this->snappedBounds}; }

/**
 * get the original bounding rectangle in document coordinates
 */
auto EditSelection::getOriginalBounds() const -> Rectangle<double> {
    return Rectangle<double>{this->contents->getOriginalBounds()};
}

/**
 * Get the rotation angle of the selection
 */
auto EditSelection::getRotation() const -> double { return this->rotation; }

/**
 * Get the source page (where the selection was done)
 */
auto EditSelection::getSourcePage() const -> PageRef { return this->contents->getSourcePage(); }

/**
 * Get the source layer (form where the Elements come)
 */
auto EditSelection::getSourceLayer() const -> Layer* { return this->contents->getSourceLayer(); }

/**
 * Sets the tool size for pen or eraser, returs an undo action
 * (or nullptr if nothing is done)
 */
auto EditSelection::setSize(double thicknessPen, double thicknessHighlighter, double thicknessEraser,
                            double thicknessShape) -> UndoActionPtr {
    return this->contents->setSize(thicknessPen, thicknessHighlighter, thicknessEraser, thicknessShape);
}

/**
 * Fills the stroke, return an undo action
 * (Or nullptr if nothing done, e.g. because there is only an image)
 */
auto EditSelection::setFill(int alphaPen, int alphaHighligther, int alphaShape) -> UndoActionPtr {
    return this->contents->setFill(alphaPen, alphaHighligther, alphaShape);
}

/**
 * Set the line style of all elements, return an undo action
 * (Or nullptr if nothing done)
 */
auto EditSelection::setLineStyle(LineStyle style) -> UndoActionPtr { return this->contents->setLineStyle(style); }

bool EditSelection::applyStyleEdit(const xoj::stylebar::StyleEdit& edit, const xoj::stylebar::StyleApplyContext& ctx) {
    UndoActionPtr action = this->contents->applyStyleEdit(edit, ctx);
    if (!action) {
        return false;
    }
    this->undo->addUndoAction(std::move(action));
    return true;
}

bool EditSelection::setLink(const LinkTargetPtr& target) {
    UndoActionPtr action = this->contents->setLink(target);
    if (!action) {
        return false;
    }
    this->undo->addUndoAction(std::move(action));
    return true;
}

auto EditSelection::getLink() const -> std::optional<LinkTargetPtr> {
    const auto elements = this->getElementsView();
    return xoj::commonLink({elements.begin(), elements.end()});
}

auto EditSelection::getLinkAt(double x, double y) const -> LinkTargetPtr {
    using namespace xoj::interaction;
    PickLayer linked;
    for (const Element* e: this->getElementsView()) {
        if (e->hasLinks()) {
            linked.elements.push_back(e);
        }
    }
    LinkedWordsCache words;
    if (const auto link = linkAmong(std::span(&linked, 1), x, y, this->view->getXournal()->getZoom(),
                                    HitPurpose::Activate, words)) {
        return link->target;
    }
    return getLink().value_or(LinkTargetPtr{});
}

/**
 * Set the color of all elements, return an undo action
 * (Or nullptr if nothing done, e.g. because there is only an image)
 */
auto EditSelection::setColor(Color color) -> UndoActionPtr { return this->contents->setColor(color); }

/**
 * Sets the font of all containing text elements, return an undo action
 * (or nullptr if there are no Text elements)
 */
auto EditSelection::setFont(const XojFont& font) -> UndoActionPtr { return this->contents->setFont(font); }

void EditSelection::setElements(const std::vector<SelectedElement>& elements) { this->contents->setElements(elements); }

auto EditSelection::getSelectedElements() const -> std::vector<SelectedElement> {
    return this->contents->getSelectedElements();
}

/**
 * Returns all containing elements of this selection
 */
auto EditSelection::getElementsView() const -> xoj::util::PointerContainerView<std::vector<Element*>> {
    return this->contents->getElementsView();
}

void EditSelection::forEachElement(std::function<void(const Element*)> f) const {
    this->contents->forEachElement(std::move(f));
}

auto EditSelection::rearrangeInsertionOrder(const OrderChange change) -> UndoActionPtr {
    std::string desc;
    const auto newPlaces = [&](InsertionOrderRef& order) {
        Element::Index i = 0;
        switch (change) {
            case OrderChange::BringToFront:
                desc = _("Arrange");
                for (auto& [_, pos]: order) {
                    pos = std::numeric_limits<Element::Index>::max();
                }
                return;
            case OrderChange::BringForward:
                desc = _("Bring forward");
                // Together, on top of the one above the uppermost: by one, however many are selected
                i = order.back().pos + 2 - static_cast<Element::Index>(order.size());
                break;
            case OrderChange::SendBackward:
                desc = _("Send backward");
                i = std::max<Element::Index>(order.front().pos - 1, 0);
                break;
            case OrderChange::SendToBack:
                desc = _("Send to back");
                break;
        }
        for (auto& [_, pos]: order) {
            pos = i++;
        }
    };
    EditRecorder edit(*this->view->getXournal()->getControl()->getDocument());
    this->contents->arrange(edit, newPlaces);
    edit.changesWholePage(this->getSourcePage());
    return edit.finish(std::move(desc));
}

/**
 * Finish the current movement
 * (should be called in the mouse-button-released event handler)
 */
void EditSelection::mouseUp(xoj::interaction::DragModifiers mods) {
    if (this->mouseDownType == CURSOR_SELECTION_HANDLE) {
        this->finishHandleDrag(mods);
        this->mouseDownType = CURSOR_SELECTION_NONE;
        this->pressedHandle.reset();
        this->updateMatrix();
        return;
    }

    const bool wasEdgePanning = this->isEdgePanning();
    if (this->dragStart) {
        const SelectionFrame& start = this->dragStart->frame;
        if (this->mouseDownType != CURSOR_SELECTION_MOVE) {
            if (this->width == start.bounds.width && this->height == start.bounds.height &&
                this->rotation == start.rotation) {
                this->setFrame(start);  // neither resized nor turned: it is not to be moved either
            }
        } else if ((this->view != this->dragStart->view || this->getFrame() != start) &&
                   getPageViewUnderCursor() == nullptr) {
            // Dropped beside the pages: it goes back where this drag took it from
            this->cancelDrag();
            if (wasEdgePanning) {
                this->ensureWithinVisibleArea();
            }
            return;
        }
    }

    // Before the release: the elements and the arrows bound to them are in their new places at the same time
    this->follower.reset();
    this->release(this->mouseDownType);

    this->dragStart.reset();
    this->mouseDownType = CURSOR_SELECTION_NONE;
    this->pressedHandle.reset();
    this->setEdgePan(false);
    updateMatrix();
    if (wasEdgePanning) {
        this->ensureWithinVisibleArea();
    }
}

void EditSelection::release(CursorSelectionType type) {
    if (auto step = this->giveElementsTheFrame(type)) {
        // Without the lock: the undo history takes it, to let the arrows follow
        this->undo->addUndoAction(std::move(step));
        this->contents->acceptReroutes();
        this->view->getXournal()->syncMediaAnimations();
    }
    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        this->refreshFrame();
    }
}

auto EditSelection::giveElementsTheFrame(CursorSelectionType type) -> UndoActionPtr {
    const PageRef page = this->view->getPage();
    const bool elsewhere = page != this->getSourcePage();
    Layer* layer = elsewhere ? page->getSelectedLayer() : this->getSourceLayer();
    auto step = this->contents->release(this->getFrame(), type, layer, page, this->view);
    if (elsewhere) {
        // The elements stay hidden there too: a drawing which has been asked for before does not know that
        this->view->rerenderRange(this->getArea());
    }
    return step;
}

void EditSelection::settle() {
    // Adding the elements is the step to undo
    std::ignore = this->giveElementsTheFrame(CURSOR_SELECTION_NONE);
    this->updateMatrix();
    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        this->refreshFrame();
    }
}

void EditSelection::mouseDown(CursorSelectionType type, double x, double y) {
    double zoom = this->view->getXournal()->getZoom();

    // None can be live (a release or a cancel ends the previous gesture), but never drop one unreverted
    this->cancelDrag();

    this->mouseDownType = type;
    this->view->getXournal()->getCursor()->setMouseSelectionType(type);
    if (type != CURSOR_SELECTION_NONE && type != CURSOR_SELECTION_HANDLE) {
        this->contents->beginGesture();
        this->dragStart = DragStart{this->view, this->getFrame()};
    }

    // A press on an element handle starts its drag
    this->pressedHandle.reset();
    if (type == CURSOR_SELECTION_HANDLE) {
        this->beginHandleDrag(x, y, zoom);
        if (!this->handleDrag) {
            // Nothing to drag after all (the pick failed and no handle was hovered): the press does nothing
            this->mouseDownType = CURSOR_SELECTION_NONE;
            this->view->getXournal()->getCursor()->setMouseSelectionType(CURSOR_SELECTION_NONE);
            return;
        }
    } else if (type != CURSOR_SELECTION_NONE && this->getSourceLayer()) {
        auto* doc = this->view->getXournal()->getControl()->getDocument();
        auto selectedView = this->getElementsView();
        std::vector<const Element*> selectedPtrs(selectedView.begin(), selectedView.end());
        std::shared_lock lock(*doc);
        auto bf = std::make_unique<BindingFollower>(*this->getSourceLayer(), selectedPtrs, doc);
        if (!bf->empty()) {
            this->follower = std::move(bf);
        }
    }
    this->moveStart = {this->snappedBounds.x, this->snappedBounds.y};
    this->lastMousePos = {x / zoom, y / zoom};
    this->moveAxis = MoveAxis::None;

    // coordinates relative to top left corner of snapped bounds in coordinate system which is not modified
    this->relMousePosX = x / zoom - this->snappedBounds.x;
    this->relMousePosY = y / zoom - this->snappedBounds.y;

    // coordinates relative to top left corner of snapped bounds in coordinate system which is rotated to make bounding
    // box edges horizontal/vertical
    cairo_matrix_transform_point(&this->cmatrix, &x, &y);
    this->relMousePosRotX = x / zoom - this->snappedBounds.x;
    this->relMousePosRotY = y / zoom - this->snappedBounds.y;
}

void EditSelection::mouseMove(double mouseX, double mouseY, bool alt, bool shift, bool ctrl) {
    double zoom = this->view->getXournal()->getZoom();
    this->lastMousePos = {mouseX / zoom, mouseY / zoom};

    if (this->mouseDownType == CURSOR_SELECTION_MOVE) {
        // compute translation (without snapping)
        double dx = mouseX / zoom - this->snappedBounds.x - this->relMousePosX;
        double dy = mouseY / zoom - this->snappedBounds.y - this->relMousePosY;

        // find corner of reduced bounding box in rotated coordinate system closest to grabbing position
        double cx = this->snappedBounds.x;
        double cy = this->snappedBounds.y;
        if ((this->relMousePosRotX > this->snappedBounds.width / 2) ==
            (this->snappedBounds.width > 0)) {  // closer to the right side
            cx += this->snappedBounds.width;
        }
        if ((this->relMousePosRotY > this->snappedBounds.height / 2) ==
            (this->snappedBounds.height > 0)) {  // closer to the lower side
            cy += this->snappedBounds.height;
        }

        // compute corner of reduced bounding box in unmodified coordinate system closest to grabbing position
        cairo_matrix_t inv = this->cmatrix;
        cairo_matrix_invert(&inv);
        cx *= zoom;
        cy *= zoom;
        cairo_matrix_transform_point(&inv, &cx, &cy);
        cx /= zoom;
        cy /= zoom;

        // compute position where unsnapped corner would move
        Point p = Point(cx + dx, cy + dy);

        // snap this corner, to the lines of the page which shows the selection now
        snappingHandler.setPageRef(this->view->getPage());
        p = snappingHandler.snapToGrid(p, alt);

        if (!shift) {
            this->moveAxis = MoveAxis::None;
        } else if (this->moveAxis == MoveAxis::None) {
            const double totalX = mouseX / zoom - this->relMousePosX - this->moveStart.x;
            const double totalY = mouseY / zoom - this->relMousePosY - this->moveStart.y;
            // Ignore pointer jitter before choosing the axis.
            if (std::max(std::abs(totalX), std::abs(totalY)) >= 3.0 / zoom) {
                this->moveAxis = std::abs(totalX) >= std::abs(totalY) ? MoveAxis::Horizontal : MoveAxis::Vertical;
            }
        }
        // Keep the locked coordinate at the drag origin, even when the grid snaps the other coordinate.
        if (shift && this->moveAxis == MoveAxis::None) {
            p.x = cx + this->moveStart.x - this->snappedBounds.x;
            p.y = cy + this->moveStart.y - this->snappedBounds.y;
        } else if (this->moveAxis == MoveAxis::Horizontal) {
            p.y = cy + this->moveStart.y - this->snappedBounds.y;
        } else if (this->moveAxis == MoveAxis::Vertical) {
            p.x = cx + this->moveStart.x - this->snappedBounds.x;
        }

        // move
        if (!this->edgePanInhibitNext) {
            moveSelection(p.x - cx, p.y - cy, false, false);
            // Not yet if nothing has moved: a pen which rests sends events too, with another pressure, and a click on
            // an object which is partly out of view would take it along
            if (!this->dragStart || this->view != this->dragStart->view || this->getFrame() != this->dragStart->frame) {
                this->setEdgePan(true);
            }
        } else {
            this->edgePanInhibitNext = false;
        }
    } else if (this->mouseDownType == CURSOR_SELECTION_HANDLE) {
        if (this->handleDrag) {
            // The page need not be drawn again: the selection shows the dragged element
            this->handleDrag->move(mouseX / zoom, mouseY / zoom, {shift, alt, ctrl});
            this->refreshFrame();  // the frame follows the element, which may leave its old box
        }
    } else if (this->mouseDownType == CURSOR_SELECTION_ROTATE) {  // catch rotation here
        double rdx = mouseX / zoom - this->snappedBounds.x - this->snappedBounds.width / 2;
        double rdy = mouseY / zoom - this->snappedBounds.y - this->snappedBounds.height / 2;

        // The rotate handle sits above the box (at -90 degrees from the center): the unrotated selection is at angle 0
        const double angle = std::remainder(atan2(rdy, rdx) + std::numbers::pi / 2, 2 * std::numbers::pi);
        this->rotation = snappingHandler.snapAngle(angle, false);
        this->view->getXournal()->getCursor()->setRotationAngle(180 / std::numbers::pi * this->rotation);
    } else {
        // Translate mouse position into rotated coordinate system:
        double rx = mouseX;
        double ry = mouseY;
        cairo_matrix_transform_point(&this->cmatrix, &rx, &ry);
        rx /= zoom;
        ry /= zoom;

        double minSize = MINPIXSIZE / zoom;

        // store pull direction value
        int xSide = 0;
        int ySide = 0;
        if (this->mouseDownType == CURSOR_SELECTION_TOP_LEFT) {
            xSide = -1;
            ySide = -1;
        } else if (this->mouseDownType == CURSOR_SELECTION_TOP_RIGHT) {
            xSide = 1;
            ySide = -1;
        } else if (this->mouseDownType == CURSOR_SELECTION_BOTTOM_LEFT) {
            xSide = -1;
            ySide = 1;
        } else if (this->mouseDownType == CURSOR_SELECTION_BOTTOM_RIGHT) {
            xSide = 1;
            ySide = 1;
        } else if (this->mouseDownType == CURSOR_SELECTION_TOP) {
            ySide = -1;
        } else if (this->mouseDownType == CURSOR_SELECTION_BOTTOM) {
            ySide = 1;
        } else if (this->mouseDownType == CURSOR_SELECTION_LEFT) {
            xSide = -1;
        } else if (this->mouseDownType == CURSOR_SELECTION_RIGHT) {
            xSide = 1;
        }
        // sanity check
        if (xSide || ySide) {
            // get normalized direction vector for input interpretation (dependent on aspect ratio)
            double diag = hypot(xSide * this->width, ySide * this->height);
            double nx = xSide * this->width / diag;
            double ny = ySide * this->height / diag;

            int xMul = (xSide + 1) / 2;
            int yMul = (ySide + 1) / 2;
            double xOffset =
                    (rx - this->x) - this->width * xMul;  // x-offset from corner/side that is used for resizing
            double yOffset =
                    (ry - this->y) - this->height * yMul;  // y-offset from corner/side that is used for resizing

            // calculate scale factor using dot product. Could be negative if mirroring
            double f = (xOffset * nx + yOffset * ny + diag) / diag;
            f = std::copysign(std::max(std::abs(f), minSize / std::min(std::abs(this->width), std::abs(this->height))),
                              f);

            const auto labelled = this->contents->labelledShapesAtBase();
            const auto transformAt = [&](double cand) {
                auto [nb, nsb] = this->scaledBounds(xSide ? cand : 1.0, ySide ? cand : 1.0, xSide == -1, ySide == -1);
                return this->contents->transformFor({nb, nsb, this->rotation});
            };
            f = clampScaleForLabels(labelled.shapes, f, transformAt);

            scaleShift(xSide ? f : 1, ySide ? f : 1, xSide == -1, ySide == -1, false);

            // in each case first scale without snapping consideration then snap
            // take care that wSnap and hSnap are not too small
            snappingHandler.setPageRef(this->view->getPage());
            double snappedX =
                    snappingHandler.snapHorizontally(this->snappedBounds.x + this->snappedBounds.width * xMul, alt);
            double snappedY =
                    snappingHandler.snapVertically(this->snappedBounds.y + this->snappedBounds.height * yMul, alt);
            double dx = snappedX - this->snappedBounds.x - this->snappedBounds.width * xMul;
            double dy = snappedY - this->snappedBounds.y - this->snappedBounds.height * yMul;
            double fx = (std::abs(this->snappedBounds.width) > minSize) ?
                                (this->snappedBounds.width + dx * xSide) / this->snappedBounds.width :
                                1;
            double fy = (std::abs(this->snappedBounds.height) > minSize) ?
                                (this->snappedBounds.height + dy * ySide) / this->snappedBounds.height :
                                1;
            f = (((std::abs(dx) < std::abs(dy)) && (fx != 1)) || fy == 1) ? fx : fy;
            f = (std::abs(this->width) * std::abs(f) < minSize || std::abs(this->height) * std::abs(f) < minSize) ? 1 :
                                                                                                                    f;
            f = clampScaleForLabels(labelled.shapes, f, transformAt);
            scaleShift(xSide ? f : 1, ySide ? f : 1, xSide == -1, ySide == -1, false);

            this->view->getXournal()->getCursor()->setMirror(this->width * this->height < 0);
        }
    }

    this->view->getXournal()->repaintSelection();

    if (this->mouseDownType == CURSOR_SELECTION_MOVE) {
        XojPageView* v = getPageViewUnderCursor();

        if (v && v != this->view) {
            XournalView* xournal = this->view->getXournal();
            const auto pageNr = xournal->getControl()->getDocument()->indexOf(v->getPage());

            xournal->pageSelected(pageNr);

            translateToView(v);
        }
    }

    if (this->mouseDownType != CURSOR_SELECTION_HANDLE && this->follower) {
        if (this->view->getPage() == this->getSourcePage()) {
            this->updateBindingFollower();
        }
    }
}

bool EditSelection::onModifierKeyEvent(const KeyEvent& event, bool pressed) {
    const bool dragging = this->mouseDownType == CURSOR_SELECTION_HANDLE && this->handleDrag;
    if (this->mouseDownType != CURSOR_SELECTION_MOVE && !dragging) {
        return false;
    }
    const bool shiftKey = event.keyval == GDK_KEY_Shift_L || event.keyval == GDK_KEY_Shift_R;
    const bool altKey = event.keyval == GDK_KEY_Alt_L || event.keyval == GDK_KEY_Alt_R;
    const bool ctrlKey = event.keyval == GDK_KEY_Control_L || event.keyval == GDK_KEY_Control_R;
    if (!shiftKey && !altKey && !(dragging && ctrlKey)) {
        return false;
    }
    const bool shift = shiftKey ? pressed : (event.state & GDK_SHIFT_MASK) != 0;
    const bool alt = altKey ? pressed : (event.state & GDK_ALT_MASK) != 0;
    const bool ctrl = ctrlKey ? pressed : (event.state & GDK_CONTROL_MASK) != 0;
    const double zoom = this->view->getXournal()->getZoom();
    // The last pointer position again with the new modifiers, without waiting for a motion
    mouseMove(this->lastMousePos.x * zoom, this->lastMousePos.y * zoom, alt, shift, ctrl);
    return true;
}

auto EditSelection::scaledBounds(double fx, double fy, bool changeLeft, bool changeTop) const
        -> std::pair<Rectangle<double>, Rectangle<double>> {
    const double dx = changeLeft ? this->snappedBounds.width * (1 - fx) : 0;
    const double dy = changeTop ? this->snappedBounds.height * (1 - fy) : 0;
    Rectangle<double> b{this->x + dx + (this->x - this->snappedBounds.x) * (fx - 1),
                        this->y + dy + (this->y - this->snappedBounds.y) * (fy - 1), this->width * fx,
                        this->height * fy};
    Rectangle<double> sb{this->snappedBounds.x + dx, this->snappedBounds.y + dy, this->snappedBounds.width * fx,
                         this->snappedBounds.height * fy};

    // compute new rotation center and compensate for changed rotation centers
    const double cx = sb.x + sb.width / 2;
    const double cy = sb.y + sb.height / 2;
    const double zoom = this->view->getXournal()->getZoom();
    double cxRot = cx * zoom;
    double cyRot = cy * zoom;
    cairo_matrix_t inv = this->cmatrix;
    cairo_matrix_invert(&inv);
    cairo_matrix_transform_point(&inv, &cxRot, &cyRot);
    cxRot /= zoom;
    cyRot /= zoom;
    const double compX = cxRot - cx;
    const double compY = cyRot - cy;
    b.x += compX;
    b.y += compY;
    sb.x += compX;
    sb.y += compY;
    return {b, sb};
}

// scales with scale factors fx and fy fixing the corner of the reduced bounding box defined by changeLeft and
// changeTop
void EditSelection::scaleShift(double fx, double fy, bool changeLeft, bool changeTop, bool repaint) {
    double dx = (changeLeft) ? this->snappedBounds.width * (1 - fx) : 0;
    double dy = (changeTop) ? this->snappedBounds.height * (1 - fy) : 0;
    this->width *= fx;
    this->height *= fy;
    this->snappedBounds.width *= fx;
    this->snappedBounds.height *= fy;

    this->x += dx + (this->x - this->snappedBounds.x) * (fx - 1);
    this->y += dy + (this->y - this->snappedBounds.y) * (fy - 1);
    this->snappedBounds.x += dx;
    this->snappedBounds.y += dy;

    // compute new rotation center
    double cx = this->snappedBounds.x + this->snappedBounds.width / 2;
    double cy = this->snappedBounds.y + this->snappedBounds.height / 2;
    // transform it back with old rotation center
    double zoom = this->view->getXournal()->getZoom();
    double cxRot = cx * zoom;
    double cyRot = cy * zoom;
    cairo_matrix_t inv = this->cmatrix;
    cairo_matrix_invert(&inv);
    cairo_matrix_transform_point(&inv, &cxRot, &cyRot);
    cxRot /= zoom;
    cyRot /= zoom;
    // move to compensate for changed rotation centers
    moveSelection(cxRot - cx, cyRot - cy, false, repaint);
}

auto EditSelection::getPageViewUnderCursor() -> XojPageView* {
    double zoom = view->getXournal()->getZoom();

    // get grabbing hand position
    auto p = this->view->getPixelPosition();
    double hx = p.x + (this->snappedBounds.x + this->relMousePosX) * zoom;
    double hy = p.y + (this->snappedBounds.y + this->relMousePosY) * zoom;


    Layout* layout = this->view->getXournal()->getLayout();
    XojPageView* v = layout->getPageViewAt(static_cast<int>(hx), static_cast<int>(hy));

    return v;
}

/**
 * Translate all coordinates which are relative to the current view to the new view,
 * and set the attribute view to the new view
 */
void EditSelection::translateToView(XojPageView* v) {
    double zoom = view->getXournal()->getZoom();

    double ox = this->snappedBounds.x - this->x;
    double oy = this->snappedBounds.y - this->y;

    auto diff = this->view->getPixelPosition() - v->getPixelPosition();

    this->x += diff.x / zoom;
    this->y += diff.y / zoom;
    this->snappedBounds.x = this->x + ox;
    this->snappedBounds.y = this->y + oy;
    this->moveStart.x += diff.x / zoom;
    this->moveStart.y += diff.y / zoom;
    this->lastMousePos.x += diff.x / zoom;
    this->lastMousePos.y += diff.y / zoom;

    this->view = v;
    if (this->follower) {
        if (this->view->getPage() != this->getSourcePage()) {
            this->restoreBindingFollower();
        } else {
            this->updateBindingFollower();
        }
    }
    if (auto* xv = this->view->getXournal()) {
        xv->syncMediaAnimations();
    }
}

void EditSelection::copySelection() {
    if (this->getElementsView().size() == 0) {
        return;
    }
    EditRecorder edit(*this->view->getXournal()->getControl()->getDocument());
    this->contents->continueWithCopies(edit);
    this->undo->addUndoAction(edit.finish(_("Insert elements")));
    // The page shows the originals from now on
    this->getSourceView()->rerenderRange(this->getArea());
    this->view->getXournal()->syncMediaAnimations();
}

/**
 * If the selection should moved (or rescaled)
 */
auto EditSelection::isMoving() const -> bool { return this->mouseDownType != CURSOR_SELECTION_NONE; }

auto EditSelection::getSingleElement() const -> Element* { return this->contents->getSingleElement(); }

auto EditSelection::getShownElement() const -> const Element* {
    return this->handleDrag ? &this->handleDrag->shown() : this->getSingleElement();
}

auto EditSelection::getSelectionLook() const -> xoj::interaction::SelectionLook {
    const Element* e = this->getSingleElement();
    return e ? xoj::interaction::interactionFor(*e).selectionLook(*e) : xoj::interaction::SelectionLook::Frame;
}

auto EditSelection::getPressedHandle() const -> const std::optional<xoj::interaction::ElementHandle>& {
    return this->pressedHandle;
}

bool EditSelection::hasHandleDrag() const { return this->handleDrag != nullptr; }

bool EditSelection::cancelDrag() {
    if (!this->handleDrag && !this->dragStart) {
        this->follower.reset();
        return false;
    }
    Range repaint;
    if (this->handleDrag) {
        const auto drag = std::move(this->handleDrag);
        this->contents->setShownInstead(nullptr);
        repaint = drag->cancel();
    } else {
        // A move, resize or rotation: the frame goes back to where it was pressed, on the page it was pressed on
        this->restoreBindingFollower();
        this->setEdgePan(false);
        this->view = this->dragStart->view;
        this->setFrame(this->dragStart->frame);
        this->view->getXournal()->syncMediaAnimations();
    }
    this->follower.reset();
    this->dragStart.reset();
    this->mouseDownType = CURSOR_SELECTION_NONE;
    this->pressedHandle.reset();
    if (repaint.isValid()) {
        this->refreshFrame();
    }
    this->updateMatrix();
    this->view->getXournal()->getCursor()->setMouseSelectionType(CURSOR_SELECTION_NONE);
    if (repaint.isValid()) {
        this->view->rerenderRange(repaint);
    }
    this->view->getXournal()->repaintSelection();
    return true;
}

void EditSelection::beginHandleDrag(double x, double y, double zoom) {
    using namespace xoj::interaction;
    Element* e = this->getSingleElement();
    if (!e) {
        return;
    }
    // The handle under the press; if picking it again fails (the pointer moved off it between the hover and the
    // press), the one that was hovered
    double fx = x;
    double fy = y;
    cairo_matrix_transform_point(&this->cmatrix, &fx, &fy);
    std::optional<std::size_t> index;
    if (this->getHandlesLookTypeAt(fx, fy, zoom, index) != CURSOR_SELECTION_HANDLE) {
        index.reset();
    }
    if (!index && this->hoveredHandle == CURSOR_SELECTION_HANDLE) {
        index = this->hoveredElementHandle;
    }
    if (!index) {
        return;
    }

    // Resolve the handle against the filtered frame handles first (since tiny-segment midpoints may be hidden)
    const auto frameHandles = this->getFrameHandles(*e);
    if (*index >= frameHandles.size()) {
        return;
    }
    const ElementHandle target = frameHandles[*index];

    // The handles are listed from the element, which is where it is shown: with this look, every release makes the
    // frame its own
    const ElementInteraction& interaction = interactionFor(*e);
    const auto rawHandles = interaction.handles(*e);
    const auto it = std::find_if(rawHandles.begin(), rawHandles.end(), [&](const ElementHandle& h) {
        return h.role == target.role && h.index == target.index;
    });
    if (it == rawHandles.end()) {
        return;
    }
    this->pressedHandle = *it;

    // The layer the element came from (the page's selected layer may have changed since)
    Layer* layer = this->getSourceLayer();
    const HandleDragContext ctx{*this->view->getXournal()->getControl(), *this->view, this->getSourcePage(), *layer,
                                zoom};
    this->handleDrag = interaction.beginHandleDrag(*e, *this->pressedHandle, ctx);
    if (!this->handleDrag) {
        this->pressedHandle.reset();
        return;
    }
    this->contents->setShownInstead(&this->handleDrag->shown());
}

void EditSelection::finishHandleDrag(xoj::interaction::DragModifiers mods) {
    if (!this->handleDrag) {
        return;
    }
    const auto drag = std::move(this->handleDrag);
    this->contents->setShownInstead(nullptr);
    xoj::interaction::HandleDragResult result = drag->finish(mods);
    if (result.undo) {
        this->undo->addUndoAction(std::move(result.undo));
    }
    this->refreshFrame();  // now that the shape has its last route
    this->view->rerenderRange(result.repaint);
    this->view->getXournal()->repaintSelection();
}

bool EditSelection::removeElementHandle(const xoj::interaction::ElementHandle& handle) {
    using namespace xoj::interaction;
    Element* e = this->getSingleElement();
    Layer* layer = this->getSourceLayer();
    if (!e || !layer) {
        return false;
    }
    const double zoom = this->view->getXournal()->getZoom();
    const HandleDragContext ctx{*this->view->getXournal()->getControl(), *this->view, this->getSourcePage(), *layer,
                                zoom};
    HandleDragResult result = interactionFor(*e).removeHandle(*e, handle, ctx);
    if (!result.undo) {
        return false;
    }
    this->hoveredHandle = CURSOR_SELECTION_NONE;
    this->hoveredElementHandle.reset();
    this->undo->addUndoAction(std::move(result.undo));
    this->refreshFrame();
    this->view->rerenderRange(result.repaint);
    this->view->getXournal()->repaintSelection();
    return true;
}

bool EditSelection::removeHandleAt(double x, double y) {
    using namespace xoj::interaction;
    if (this->getSelectionLook() != SelectionLook::Handles) {
        return false;
    }
    Element* e = this->getSingleElement();
    if (!e) {
        return false;
    }
    const double zoom = this->view->getXournal()->getZoom();
    double fx = x;
    double fy = y;
    cairo_matrix_transform_point(&this->cmatrix, &fx, &fy);
    std::optional<std::size_t> index;
    if (this->getHandlesLookTypeAt(fx, fy, zoom, index) != CURSOR_SELECTION_HANDLE || !index) {
        return false;
    }
    const auto frameHandles = this->getFrameHandles(*this->getShownElement());
    if (*index >= frameHandles.size() || frameHandles[*index].role != HandleRole::Point) {
        return false;
    }
    const ElementHandle target = frameHandles[*index];
    this->cancelDrag();
    const auto rawHandles = interactionFor(*e).handles(*e);
    const auto it = std::find_if(rawHandles.begin(), rawHandles.end(), [&](const ElementHandle& h) {
        return h.role == target.role && h.index == target.index;
    });
    if (it == rawHandles.end()) {
        return false;
    }
    return this->removeElementHandle(*it);
}

bool EditSelection::removeHoveredHandle() {
    using namespace xoj::interaction;
    if (this->getSelectionLook() != SelectionLook::Handles || this->hoveredHandle != CURSOR_SELECTION_HANDLE ||
        !this->hoveredElementHandle) {
        return false;
    }
    Element* e = this->getSingleElement();
    if (!e) {
        return false;
    }
    const auto frameHandles = this->getFrameHandles(*this->getShownElement());
    if (*this->hoveredElementHandle >= frameHandles.size() ||
        frameHandles[*this->hoveredElementHandle].role != HandleRole::Point) {
        return false;
    }
    const ElementHandle target = frameHandles[*this->hoveredElementHandle];
    this->cancelDrag();
    const auto rawHandles = interactionFor(*e).handles(*e);
    const auto it = std::find_if(rawHandles.begin(), rawHandles.end(), [&](const ElementHandle& h) {
        return h.role == target.role && h.index == target.index;
    });
    if (it == rawHandles.end()) {
        return false;
    }
    return this->removeElementHandle(*it);
}

void EditSelection::refreshFrame() {
    Range bounds;
    Range snapping;
    this->contents->forEachElement([&](const Element* e) {
        bounds = bounds.unite(Range(e->getSelectionBounds()));
        snapping = snapping.unite(Range(e->getSnappedBounds()));
    });
    if (!bounds.isValid()) {
        return;
    }
    const Rectangle<double> frame = frameAround(bounds, 2. * this->btnWidth / this->view->getXournal()->getZoom());
    this->x = frame.x;
    this->y = frame.y;
    this->width = frame.width;
    this->height = frame.height;
    this->snappedBounds = Rectangle<double>(snapping);
    this->rotation = 0;
    this->updateMatrix();
    this->contents->resetFrame(this->getRect(), this->snappedBounds);
}

auto EditSelection::toFrame(xoj::util::Point<double> p) const -> xoj::util::Point<double> {
    // From where the last release left the elements to where the running gesture shows them
    const Rectangle<double> orig = this->contents->getFrame().bounds;
    const double fx = orig.width != 0.0 ? this->width / orig.width : 1.0;
    const double fy = orig.height != 0.0 ? this->height / orig.height : 1.0;
    return {this->x + (p.x - orig.x) * fx, this->y + (p.y - orig.y) * fy};
}

auto EditSelection::fromFrame(xoj::util::Point<double> p) const -> xoj::util::Point<double> {
    const Rectangle<double> orig = this->contents->getFrame().bounds;
    const double fx = orig.width != 0.0 && this->width != 0.0 ? this->width / orig.width : 1.0;
    const double fy = orig.height != 0.0 && this->height != 0.0 ? this->height / orig.height : 1.0;
    return {orig.x + (p.x - this->x) / fx, orig.y + (p.y - this->y) / fy};
}

auto EditSelection::getFrameHandles(const Element& e) const -> std::vector<xoj::interaction::ElementHandle> {
    constexpr double MIN_MIDPOINT_SEGMENT_PX = 28.0;
    auto handles = xoj::interaction::interactionFor(e).handles(e);
    for (auto& h: handles) {
        h.pos = this->toFrame(h.pos);
    }
    const double zoom = this->view->getXournal()->getZoom();
    auto findVertex = [&](std::size_t idx) -> std::optional<xoj::util::Point<double>> {
        for (const auto& h: handles) {
            if (h.role != xoj::interaction::HandleRole::Midpoint && h.index == idx) {
                return h.pos;
            }
        }
        return std::nullopt;
    };
    std::erase_if(handles, [&](const xoj::interaction::ElementHandle& h) {
        if (h.role != xoj::interaction::HandleRole::Midpoint) {
            return false;
        }
        const auto a = findVertex(h.index);
        const auto b = findVertex(h.index + 1);
        if (!a || !b) {
            return false;
        }
        return std::hypot(b->x - a->x, b->y - a->y) * zoom < MIN_MIDPOINT_SEGMENT_PX;
    });
    return handles;
}

auto EditSelection::getHandlesLookTypeAt(double x, double y, double zoom, std::optional<std::size_t>& handle) const
        -> CursorSelectionType {
    using namespace xoj::interaction;
    handle.reset();
    const Element* e = this->getShownElement();
    if (!e) {
        return CURSOR_SELECTION_NONE;
    }
    const HitContext ctx{zoom, HitPurpose::Pick};
    const xoj::util::Point<double> frame(x / zoom, y / zoom);

    // The element's handles first, then the element itself
    const auto handles = this->getFrameHandles(*e);
    const HandleSet set{e, handles};
    if (const Picked onHandle = pickAt({}, frame.x, frame.y, ctx, {.handles = std::span(&set, 1)})) {
        handle = onHandle.hit.handle;
        return CURSOR_SELECTION_HANDLE;
    }
    const xoj::util::Point<double> own = this->fromFrame(frame);
    const PickLayer self{{e}};
    if (pickAt(std::span(&self, 1), own.x, own.y, ctx)) {
        return CURSOR_SELECTION_MOVE;
    }
    // Inside the box but off the element: the press falls through to the page
    return CURSOR_SELECTION_NONE;
}


/**
 * Move the selection
 */

void EditSelection::updateMatrix() {
    double zoom = this->view->getXournal()->getZoom();
    // store rotation matrix for pointer use; the center of the rotation is the center of the bounding box
    double rx = (this->snappedBounds.x + this->snappedBounds.width / 2) * zoom;
    double ry = (this->snappedBounds.y + this->snappedBounds.height / 2) * zoom;

    cairo_matrix_init_identity(&this->cmatrix);
    cairo_matrix_translate(&this->cmatrix, rx, ry);
    cairo_matrix_rotate(&this->cmatrix, -this->rotation);
    cairo_matrix_translate(&this->cmatrix, -rx, -ry);
}

auto EditSelection::overlapsPage() const -> bool {
    const auto& b = this->snappedBounds;
    return std::max(b.x, b.x + b.width) >= 0 && std::min(b.x, b.x + b.width) <= this->view->getWidth() &&
           std::max(b.y, b.y + b.height) >= 0 && std::min(b.y, b.y + b.height) <= this->view->getHeight();
}

auto EditSelection::getPageViewMovedTo(double dx, double dy) const -> XojPageView* {
    if (overlapsPage()) {
        return nullptr;
    }
    const double zoom = this->view->getXournal()->getZoom();
    const auto here = this->view->getPixelPosition();
    const int x = static_cast<int>(here.x + (this->snappedBounds.x + this->snappedBounds.width / 2) * zoom);
    const int y = static_cast<int>(here.y + (this->snappedBounds.y + this->snappedBounds.height / 2) * zoom);
    XojPageView* v = this->view->getXournal()->getLayout()->getPageViewAt(x, y);
    if (!v || v == this->view) {
        return nullptr;
    }
    // Only when the move heads that way: what lies beside its page and is moved back towards it stays
    const auto towards = v->getPixelPosition() - here;
    return dx * towards.x + dy * towards.y > 0 ? v : nullptr;
}

void EditSelection::moveSelection(double dx, double dy, bool addMoveUndo, bool repaint) {
    if (addMoveUndo && this->isMoving()) {
        return;  // The pointer has it
    }
    this->x += dx;
    this->y += dy;
    this->snappedBounds.x += dx;
    this->snappedBounds.y += dy;

    updateMatrix();

    if (addMoveUndo) {
        // There is no pointer: the selection changes pages only when the move takes it off its own
        if (XojPageView* v = getPageViewMovedTo(dx, dy)) {
            XournalView* xournal = this->view->getXournal();
            const auto pageNr = xournal->getControl()->getDocument()->indexOf(v->getPage());

            xournal->pageSelected(pageNr);

            translateToView(v);
        }
        this->release(CURSOR_SELECTION_MOVE);
    }

    if (repaint) {
        this->view->getXournal()->repaintSelection();
    }
}

bool EditSelection::scaleSelection(double factor) {
    if (this->isMoving() || !std::isfinite(factor) || factor <= 0.0 || factor == 1.0 || this->width == 0.0 ||
        this->height == 0.0) {
        return false;
    }

    this->contents->beginGesture();
    const double zoom = this->view->getXournal()->getZoom();
    const double minimumSize = MINPIXSIZE / zoom;
    if (factor < 1.0) {
        const double smallestDimension = std::min(std::abs(this->width), std::abs(this->height));
        factor = std::min(1.0, std::max(factor, minimumSize / smallestDimension));
        const auto labelled = this->contents->labelledShapesAtBase();
        factor = clampScaleForLabels(labelled.shapes, factor, [&](double cand) {
            const double centerX = this->snappedBounds.x + this->snappedBounds.width / 2.0;
            const double centerY = this->snappedBounds.y + this->snappedBounds.height / 2.0;
            auto [nb, nsb] = this->scaledBounds(cand, cand, false, false);
            const double dx = centerX - (nsb.x + nsb.width / 2.0);
            const double dy = centerY - (nsb.y + nsb.height / 2.0);
            nb.x += dx;
            nb.y += dy;
            nsb.x += dx;
            nsb.y += dy;
            return this->contents->transformFor({nb, nsb, this->rotation});
        });
    }

    if (factor == 1.0) {
        return false;
    }

    const double centerX = this->snappedBounds.x + this->snappedBounds.width / 2.0;
    const double centerY = this->snappedBounds.y + this->snappedBounds.height / 2.0;

    // scaleShift() contains the existing rotation/matrix bookkeeping used by
    // handle-based resizing. Move the result back so keyboard resizing stays
    // centered instead of behaving like a top-left handle drag.
    this->scaleShift(factor, factor, false, false, false);
    const double newCenterX = this->snappedBounds.x + this->snappedBounds.width / 2.0;
    const double newCenterY = this->snappedBounds.y + this->snappedBounds.height / 2.0;
    this->moveSelection(centerX - newCenterX, centerY - newCenterY, false, true);

    this->release(CURSOR_SELECTION_NONE);
    return true;
}

void EditSelection::updateBindingFollower() {
    if (!this->follower || this->follower->empty()) {
        return;
    }
    auto* doc = this->view->getXournal()->getControl()->getDocument();
    Range changed;
    {
        const DocumentWrite write(*doc);
        changed = this->follower->update([this](const Element& e) { return this->copyAsShown(e); });
    }
    if (changed.isValid()) {
        this->getSourceView()->rerenderRange(changed);
    }
}

void EditSelection::restoreBindingFollower() {
    if (!this->follower || this->follower->empty()) {
        return;
    }
    auto* doc = this->view->getXournal()->getControl()->getDocument();
    Range changed;
    {
        const DocumentWrite write(*doc);
        changed = this->follower->restore();
    }
    if (changed.isValid()) {
        this->getSourceView()->rerenderRange(changed);
    }
}

void EditSelection::setEdgePan(bool pan) {
    if (pan && !this->edgePanHandler) {
        this->edgePanHandler =
                g_timeout_add(1000 / PAN_TIMER_RATE, xoj::util::wrap_v<EditSelection::handleEdgePan>, this);
    } else if (!pan) {
        this->edgePanHandler.cancel();
        this->edgePanInhibitNext = false;
    }
}

bool EditSelection::isEdgePanning() const { return this->edgePanHandler; }

bool EditSelection::handleEdgePan(EditSelection* self) {
    if (self->view->getXournal()->getControl()->getZoomControl()->isZoomPresentationMode()) {
        self->edgePanHandler.consume();
        self->edgePanInhibitNext = false;
        return false;
    }


    Layout* layout = self->view->getXournal()->getLayout();
    const Settings* const settings = self->getView()->getXournal()->getControl()->getSettings();
    const double zoom = self->view->getXournal()->getZoom();

    // Helper function to compute scroll amount for a single dimension, based on visible region and selection bbox
    const auto computeScrollAmt = [&](double visMin, double visLen, double bboxMin, double bboxLen, double layoutSize,
                                      double relMousePos) -> double {
        const bool belowMin = bboxMin < visMin;
        const bool aboveMax = bboxMin + bboxLen > visMin + visLen;
        const double visMax = visMin + visLen;
        const double bboxMax = bboxMin + bboxLen;

        const bool isLargeSelection = bboxLen > visLen;
        const auto centerVis = (visMin + visLen / 2);
        const auto mouseDiff = (bboxMin + relMousePos * zoom - centerVis);

        // Scroll amount multiplier
        double mult = 0.0;

        const double maxMult = settings->getEdgePanMaxMult();
        int panDir = 0;

        // If the selection is larger than the view, scroll based on mouse position relative to the center of the
        // visible view Otherwise calculate bonus scroll amount due to proportion of selection out of view.
        if (isLargeSelection) {
            mult = maxMult * std::abs(mouseDiff) / (visLen);
            if (mouseDiff > 0.1 * visLen / 2.0) {
                panDir = 1;
            } else if (mouseDiff < -0.1 * visLen / 2.0) {
                panDir = -1;
            }
        } else {
            if (aboveMax) {
                panDir = 1;
                mult = maxMult * std::min(bboxLen, bboxMax - visMax) / bboxLen;
            } else if (belowMin) {
                panDir = -1;
                mult = maxMult * std::min(bboxLen, visMin - bboxMin) / bboxLen;
            }
        }

        // Base amount to translate selection (in document coordinates) per timer tick
        const double panSpeed = settings->getEdgePanSpeed();
        const double translateAmt = visLen * panSpeed / (100.0 * PAN_TIMER_RATE);

        // Amount to scroll the visible area by (in layout coordinates), accounting for multiplier
        double layoutScroll = zoom * panDir * (translateAmt * mult);

        // If scrolling past layout boundaries, clamp scroll amount to boundary
        if (visMin + layoutScroll < 0) {
            layoutScroll = -visMin;
        } else if (visMax + layoutScroll > layoutSize) {
            layoutScroll = std::max(0.0, layoutSize - visMax);
        }

        return layoutScroll;
    };
    // Compute scroll (for layout) and translation (for selection) for x and y
    const int layoutWidth = layout->getTotalPixelWidth();
    const int layoutHeight = layout->getTotalPixelHeight();
    const auto visRect = layout->getVisibleRect();
    const auto bbox = self->getBoundingBoxInView();
    const auto layoutScrollX =
            self->moveAxis == MoveAxis::Vertical ?
                    0.0 :
                    computeScrollAmt(visRect.x, visRect.width, bbox.x, bbox.width, layoutWidth, self->relMousePosX);
    const auto layoutScrollY =
            self->moveAxis == MoveAxis::Horizontal ?
                    0.0 :
                    computeScrollAmt(visRect.y, visRect.height, bbox.y, bbox.height, layoutHeight, self->relMousePosY);
    const auto translateX = layoutScrollX / zoom;
    const auto translateY = layoutScrollY / zoom;

    // Perform the scrolling
    if (self->isMoving() && (layoutScrollX != 0.0 || layoutScrollY != 0.0)) {
        layout->scrollRelative(layoutScrollX, layoutScrollY);  // May create a page
        self->moveSelection(translateX, translateY);
        self->lastMousePos.x += translateX;
        self->lastMousePos.y += translateY;

        if (XojPageView* v = self->getPageViewUnderCursor(); v && v != self->view) {
            XournalView* xournal = self->view->getXournal();
            xournal->pageSelected(xournal->getControl()->getDocument()->indexOf(v->getPage()));

            self->translateToView(v);
        }

        // To prevent the selection from jumping and to reduce jitter, block the selection movement triggered by user
        // input
        self->edgePanInhibitNext = true;

        return true;
    } else {
        // No panning, so disable the timer.
        self->edgePanHandler.consume();
        self->edgePanInhibitNext = false;

        return false;
    }
}

auto EditSelection::getBoundingBoxInView() const -> Rectangle<double> {
    auto viewpos = this->view->getPixelPosition();
    double zoom = this->view->getXournal()->getZoom();

    double sin = std::sin(this->rotation);
    double cos = std::cos(this->rotation);
    double w = std::abs(this->width * cos) + std::abs(this->height * sin);
    double h = std::abs(this->width * sin) + std::abs(this->height * cos);
    double cx = this->x + this->width / 2.0;
    double cy = this->y + this->height / 2.0;
    double minx = cx - w / 2.0;
    double miny = cy - h / 2.0;

    return {viewpos.x + minx * zoom, viewpos.y + miny * zoom, w * zoom, h * zoom};
}

auto EditSelection::getPaintBoundsInView() const -> Range {
    const auto viewpos = this->view->getPixelPosition();
    const double zoom = this->view->getXournal()->getZoom();

    const SelectionHandles::Box ext = this->getHandleLayout(zoom).extent;
    const double left = ext.x;
    const double right = ext.x + ext.w;
    const double top = ext.y;
    const double bottom = ext.y + ext.h;

    const double rx = (this->snappedBounds.x + this->snappedBounds.width / 2.0) * zoom;
    const double ry = (this->snappedBounds.y + this->snappedBounds.height / 2.0) * zoom;
    const double cosA = std::cos(this->rotation);
    const double sinA = std::sin(this->rotation);

    Range rg;
    const std::array<std::pair<double, double>, 4> corners{
            {{left, top}, {right, top}, {right, bottom}, {left, bottom}}};
    for (const auto& [cx, cy]: corners) {
        const double dx = cx - rx;
        const double dy = cy - ry;
        rg.addPoint(viewpos.x + rx + dx * cosA - dy * sinA, viewpos.y + ry + dx * sinA + dy * cosA);
    }
    if (this->handleDrag) {
        const Range fb = this->handleDrag->feedbackBounds();
        if (fb.isValid()) {
            const std::array<std::pair<double, double>, 4> fbCorners{{{fb.minX * zoom, fb.minY * zoom},
                                                                      {fb.maxX * zoom, fb.minY * zoom},
                                                                      {fb.maxX * zoom, fb.maxY * zoom},
                                                                      {fb.minX * zoom, fb.maxY * zoom}}};
            for (const auto& [cx, cy]: fbCorners) {
                const double dx = cx - rx;
                const double dy = cy - ry;
                rg.addPoint(viewpos.x + rx + dx * cosA - dy * sinA, viewpos.y + ry + dx * sinA + dy * cosA);
            }
        }
    }
    if (const auto pin = this->getPinLayout(zoom)) {
        const Range mark = pin->bounds();
        rg.addPoint(viewpos.x + mark.minX, viewpos.y + mark.minY);
        rg.addPoint(viewpos.x + mark.maxX, viewpos.y + mark.maxY);
    }
    return rg;
}

void EditSelection::setPinned(const std::optional<Rectangle<double>>& area) {
    if (area != this->pinned) {
        this->pinned = area;
        this->view->getXournal()->repaintSelection();
    }
}

auto EditSelection::getPinLayout(double zoom) const -> std::optional<SelectionPin::Layout> {
    if (!this->pinned) {
        return std::nullopt;
    }
    const auto change = xoj::util::Matrix::SCALING(zoom, zoom) * this->contents->changeSinceRelease(this->getFrame());
    const auto& p = *this->pinned;
    const SelectionPin::Corners corners{change * xoj::util::Point<double>(p.x, p.y),
                                        change * xoj::util::Point<double>(p.x + p.width, p.y),
                                        change * xoj::util::Point<double>(p.x + p.width, p.y + p.height),
                                        change * xoj::util::Point<double>(p.x, p.y + p.height)};
    if (!std::all_of(corners.begin(), corners.end(),
                     [](const auto& c) { return std::isfinite(c.x) && std::isfinite(c.y); })) {
        return std::nullopt;
    }
    return SelectionPin::computeLayout(corners, this->view->getWidth() * zoom, this->view->getHeight() * zoom);
}

void EditSelection::ensurePinnedIsVisible() const {
    const double zoom = this->view->getXournal()->getZoom();
    if (const auto pin = this->getPinLayout(zoom)) {
        const auto viewpos = this->view->getPixelPosition();
        const Range mark = pin->bounds();
        this->view->getXournal()->ensureRectIsVisible(
                floor_cast<int>(viewpos.x + mark.minX), floor_cast<int>(viewpos.y + mark.minY),
                ceil_cast<int>(mark.getWidth()), ceil_cast<int>(mark.getHeight()));
    }
}

void EditSelection::ensureWithinVisibleArea() {
    const Rectangle<double> viewRect = this->getBoundingBoxInView();
    // need to modify this to take into account the position
    // of the object, plus typecast because XojPageView takes ints
    this->view->getXournal()->ensureRectIsVisible(static_cast<int>(viewRect.x), static_cast<int>(viewRect.y),
                                                  static_cast<int>(viewRect.width), static_cast<int>(viewRect.height));
}

/**
 * Get the cursor type for the current position (if 0 then the default cursor should be used)
 */
auto EditSelection::getSelectionTypeForPos(double x, double y, double zoom) -> CursorSelectionType {
    cairo_matrix_transform_point(&this->cmatrix, &x, &y);

    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        std::optional<std::size_t> handle;
        const CursorSelectionType type = this->getHandlesLookTypeAt(x, y, zoom, handle);
        this->setHoveredHandle(type, handle);
        return type;
    }

    const SelectionHandles::Layout layout = this->getHandleLayout(zoom);
    CursorSelectionType type = layout.hitTest(x, y);
    if (type == CURSOR_SELECTION_NONE && layout.box.contains(x, y)) {
        type = CURSOR_SELECTION_MOVE;
    }
    this->setHoveredHandle(type);
    return type;
}

auto EditSelection::getHandleLayout(double zoom) const -> SelectionHandles::Layout {
    const double x1 = getXOnView() * zoom;
    const double y1 = getYOnView() * zoom;
    const double x2 = (getXOnView() + this->width) * zoom;
    const double y2 = (getYOnView() + this->height) * zoom;
    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        return SelectionHandles::computeHandlesLayout(x1, y1, x2, y2);
    }
    return SelectionHandles::computeLayout(x1, y1, x2, y2, this->btnWidth);
}

void EditSelection::setHoveredHandle(CursorSelectionType type, std::optional<std::size_t> elementHandle) {
    if (type == CURSOR_SELECTION_MOVE) {
        type = CURSOR_SELECTION_NONE;
    }
    if (type != CURSOR_SELECTION_HANDLE) {
        elementHandle.reset();
    }
    if ((type == this->hoveredHandle && elementHandle == this->hoveredElementHandle) || this->isMoving()) {
        return;
    }
    this->hoveredHandle = type;
    this->hoveredElementHandle = elementHandle;
    this->view->getXournal()->repaintSelection();
}

/**
 * Paints the selection to cr, with the given zoom factor. The coordinates of cr
 * should be relative to the provided view by getView() (use translateEvent())
 */
void EditSelection::paint(cairo_t* cr, double zoom, const xoj::view::DeviceGrid& grid) {
    const bool isResizing =
            this->mouseDownType == CURSOR_SELECTION_TOP || this->mouseDownType == CURSOR_SELECTION_BOTTOM ||
            this->mouseDownType == CURSOR_SELECTION_LEFT || this->mouseDownType == CURSOR_SELECTION_RIGHT ||
            this->mouseDownType == CURSOR_SELECTION_TOP_LEFT || this->mouseDownType == CURSOR_SELECTION_TOP_RIGHT ||
            this->mouseDownType == CURSOR_SELECTION_BOTTOM_LEFT || this->mouseDownType == CURSOR_SELECTION_BOTTOM_RIGHT;
    this->contents->paint(cr, zoom, this->getFrame(), isResizing, grid);

    cairo_matrix_t upright;
    cairo_get_matrix(cr, &upright);
    // The box and the handles are turned, the elements are already
    if (std::abs(this->rotation) > std::numeric_limits<double>::epsilon()) {
        double rx = (snappedBounds.x + snappedBounds.width / 2) * zoom;
        double ry = (snappedBounds.y + snappedBounds.height / 2) * zoom;

        cairo_translate(cr, rx, ry);
        cairo_rotate(cr, this->rotation);

        // Draw the rotation point for debugging
        // cairo_set_source_rgb(cr, 0, 1, 0);
        // cairo_rectangle(cr, 0, 0, 10, 10);
        // cairo_stroke(cr);

        cairo_translate(cr, -rx, -ry);
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        this->paintHandlesLook(cr, zoom);
        return;
    }
    const SelectionHandles::Layout layout = this->getHandleLayout(zoom);

    GdkRGBA selectionColor = view->getCanvasColor(CanvasRole::Selection);

    // The box: a solid hairline on whole pixels, with the translucent fill
    const double bx = std::floor(layout.box.x) + 0.5;
    const double by = std::floor(layout.box.y) + 0.5;
    const double bw = std::floor(layout.box.x + layout.box.w) + 0.5 - bx;
    const double bh = std::floor(layout.box.y + layout.box.h) + 0.5 - by;
    cairo_set_dash(cr, nullptr, 0, 0);
    cairo_set_line_width(cr, SelectionHandles::Metrics::BOX_STROKE);
    cairo_rectangle(cr, bx, by, bw, bh);
    const auto fill = GdkRGBA{selectionColor.red, selectionColor.green, selectionColor.blue,
                              static_cast<float>(CanvasColors::fillAlpha(CanvasRole::Selection))};
    gdk_cairo_set_source_rgba(cr, &fill);
    cairo_fill_preserve(cr);
    gdk_cairo_set_source_rgba(cr, &selectionColor);
    cairo_stroke(cr);

    if (const auto pin = this->getPinLayout(zoom)) {
        // The object has been turned already, and the pin stays upright. The handles are above it
        cairo_matrix_t turned;
        cairo_get_matrix(cr, &turned);
        cairo_set_matrix(cr, &upright);
        SelectionPin::paint(cr, *pin, Util::GdkRGBA_to_rgb(selectionColor));
        cairo_set_matrix(cr, &turned);
    }

    ToolHandler* toolHandler = view->getXournal()->getControl()->getToolHandler();
    if (!toolHandler->activeCanvasTool().pansView()) {
        this->paintHandles(cr, layout);
    }
}

void EditSelection::paintHandlesLook(cairo_t* cr, double zoom) const {
    const Element* e = this->getShownElement();
    if (!e) {
        return;
    }
    // The dots show the selection, like the box of the Frame look: they are painted with every tool
    const GdkRGBA selectionColor = view->getCanvasColor(CanvasRole::Selection);
    if (this->handleDrag) {
        this->handleDrag->paintFeedback(cr, zoom);
    }
    const auto handles = this->getFrameHandles(*e);
    const std::optional<xoj::interaction::ElementHandle> active =
            (this->handleDrag && this->pressedHandle) ?
                    std::optional<xoj::interaction::ElementHandle>(
                            this->handleDrag->activeHandle().value_or(*this->pressedHandle)) :
                    std::nullopt;
    for (std::size_t i = 0; i < handles.size(); ++i) {
        using SelectionHandles::DotState;
        DotState state = DotState::Normal;
        if (active && active->index == handles[i].index && active->role == handles[i].role) {
            state = DotState::Dragged;
        } else if (this->hoveredHandle == CURSOR_SELECTION_HANDLE && this->hoveredElementHandle == i) {
            state = DotState::Hovered;
        }
        SelectionHandles::paintHandleDot(cr, handles[i].pos.x * zoom, handles[i].pos.y * zoom, handles[i].role, state,
                                         selectionColor);
    }
}

void EditSelection::paintHandles(cairo_t* cr, const SelectionHandles::Layout& layout) const {
    using namespace SelectionHandles;
    const GdkRGBA selectionColor = view->getCanvasColor(CanvasRole::Selection);
    // Handles have a solid white face on any page, so they read as grabbable controls on dark and light pages alike
    const GdkRGBA face = Util::argb_to_GdkRGBA(Colors::white);

    // Stem of the rotate handle
    if (layout.find(CURSOR_SELECTION_ROTATE)) {
        cairo_set_line_width(cr, Metrics::BOX_STROKE);
        gdk_cairo_set_source_rgba(cr, &selectionColor);
        cairo_move_to(cr, layout.stemX, layout.stemFromY);
        cairo_line_to(cr, layout.stemX, layout.stemToY);
        cairo_stroke(cr);
    }

    auto path = [cr](const Handle& h, double inset) {
        const double x = h.visual.x + inset;
        const double y = h.visual.y + inset;
        const double w = h.visual.w - 2 * inset;
        const double hh = h.visual.h - 2 * inset;
        double r = Metrics::CORNER_RADIUS;
        switch (h.shape) {
            case SelectionHandles::Shape::Circle:
                cairo_new_sub_path(cr);
                cairo_arc(cr, x + w / 2, y + hh / 2, w / 2, 0, 2 * std::numbers::pi);
                return;
            case SelectionHandles::Shape::Pill:
                r = std::min(w, hh) / 2;
                break;
            case SelectionHandles::Shape::Square:
                break;
        }
        cairo_new_sub_path(cr);
        cairo_arc(cr, x + w - r, y + r, r, -std::numbers::pi / 2, 0);
        cairo_arc(cr, x + w - r, y + hh - r, r, 0, std::numbers::pi / 2);
        cairo_arc(cr, x + r, y + hh - r, r, std::numbers::pi / 2, std::numbers::pi);
        cairo_arc(cr, x + r, y + r, r, std::numbers::pi, 3 * std::numbers::pi / 2);
        cairo_close_path(cr);
    };

    // Resize handles first, the rotate handle on top
    for (const Role role: {Role::Resize, Role::Rotate}) {
        for (const Handle& h: layout.handles) {
            if (h.role != role || !h.visible) {
                continue;
            }
            const bool hovered = h.type == this->hoveredHandle;
            // Face with an accent outline; the hovered one is filled with the accent
            path(h, Metrics::HANDLE_STROKE / 2);
            gdk_cairo_set_source_rgba(cr, hovered ? &selectionColor : &face);
            cairo_fill_preserve(cr);
            cairo_set_line_width(cr, Metrics::HANDLE_STROKE);
            gdk_cairo_set_source_rgba(cr, &selectionColor);
            cairo_stroke(cr);
        }
    }
}

void EditSelection::invalidateRenderBuffer() { this->contents->invalidateRenderBuffer(); }

bool EditSelection::hasPendingRescale() const { return this->contents->hasPendingRescale(); }

auto EditSelection::getView() -> XojPageView* { return this->view; }

auto EditSelection::getSourceView() const -> XojPageView* { return this->contents->getSourceView(); }

void EditSelection::serialize(ObjectOutputStream& out) const {
    out.writeObject("EditSelection");

    out.writeDouble(this->x);
    out.writeDouble(this->y);
    out.writeDouble(this->width);
    out.writeDouble(this->height);

    out.writeDouble(this->snappedBounds.x);
    out.writeDouble(this->snappedBounds.y);
    out.writeDouble(this->snappedBounds.width);
    out.writeDouble(this->snappedBounds.height);

    out.writeDouble(this->rotation);

    this->contents->serialize(out);
    out.endObject();

    out.writeInt(static_cast<int>(this->getElementsView().size()));
    // A copied arrow keeps its bindings to the shapes that are copied with it: the others are dormant for the copy
    std::vector<const Element*> copied;
    for (const Element* e: this->getElementsView()) {
        copied.push_back(e);
    }
    const xoj::shape::ElementBindingTargets targets(copied);
    for (const Element* e: copied) {
        // The selection itself keeps its bindings and its frame: only the copy loses the ones and is written upright,
        // with the rotation beside it
        const auto copy = this->contents->copyUpright(*e);
        if (copy->getType() == ELEMENT_SHAPE) {
            if (auto* shape = static_cast<Shape*>(copy.get()); !shape->isClosed()) {
                xoj::shape::dropDormant({shape}, targets);
            }
        }
        copy->serialize(out);
    }
}

void EditSelection::readSerialized(ObjectInputStream& in) {
    in.readObject("EditSelection");
    this->x = in.readDouble();
    this->y = in.readDouble();
    this->width = in.readDouble();
    this->height = in.readDouble();

    double xSnap = in.readDouble();
    double ySnap = in.readDouble();
    double wSnap = in.readDouble();
    double hSnap = in.readDouble();
    this->snappedBounds = Rectangle<double>{xSnap, ySnap, wSnap, hSnap};

    this->rotation = in.readDouble();
    // The elements are placed by these numbers: they are checked as theirs are
    if (!Point::isPlace(this->x, this->y) || !Point::isPlace(this->width, this->height) ||
        !Point::isPlace(xSnap, ySnap) || !Point::isPlace(wSnap, hSnap) || !std::isfinite(this->rotation)) {
        throw InputStreamException("A selection with a damaged position", __FILE__, __LINE__);
    }

    this->contents->readSerialized(in);

    in.endObject();
}
