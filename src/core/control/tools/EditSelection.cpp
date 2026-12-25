#include "EditSelection.h"

#include <algorithm>  // for min, max, stable_sort
#include <cmath>      // for abs, cos, sin, cop...
#include <cstddef>    // for size_t
#include <limits>     // for numeric_limits
#include <memory>     // for make_unique, __sha...
#include <numbers>    // for pi
#include <numeric>    // for reduce
#include <optional>   // for optional
#include <span>       // for span
#include <string>     // for string
#include <utility>
#include <vector>  // for vector

#include <gdk/gdk.h>  // for gdk_cairo_set_sour...
#include <gdk/gdkkeysyms.h>

#include "control/Control.h"                         // for Control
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
#include "model/Element.h"   // for Element::Index
#include "model/ElementInsertionPosition.h"
#include "model/Layer.h"                          // for Layer
#include "model/LineStyle.h"                      // for LineStyle
#include "model/Point.h"                          // for Point
#include "model/Shape.h"                          // for Shape
#include "model/ShapeBinding.h"                   // for rerouteBindings, LayerBindingTargets
#include "model/ShapeIds.h"                       // for remapIds
#include "model/XojPage.h"                        // for XojPage
#include "undo/ArrangeUndoAction.h"               // for ArrangeUndoAction
#include "undo/InsertUndoAction.h"                // for InsertsUndoAction
#include "undo/UndoRedoHandler.h"                 // for UndoRedoHandler
#include "util/Range.h"                           // for Range
#include "util/Util.h"                            // for cairo_set_dash_from_vector
#include "util/glib_casts.h"                      // for wrap_v
#include "util/i18n.h"                            // for _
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

namespace SelectionFactory {
/// @return Bounds and SnappingBounds
static auto computeBoxes(const InsertionOrder& elts) -> std::pair<Range, Range> {
    return std::transform_reduce(
            elts.begin(), elts.end(), std::pair<Range, Range>(),
            [](auto&& p, auto&& q) {
                return std::pair<Range, Range>(p.first.unite(q.first), p.second.unite(q.second));
            },
            [](auto&& e) { return std::make_pair(Range(e.e->getSelectionBounds()), Range(e.e->getSnappedBounds())); });
}

auto createFromFloatingElement(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view, ElementPtr eOwn,
                               Element::Index pos) -> std::unique_ptr<EditSelection> {
    auto* e = eOwn.get();  // Order of parameter evaluation is unspecified, eOwn.get() must be evaluated before moving
    InsertionOrder i{1};
    i[0] = InsertionPosition{std::move(eOwn), pos};
    return std::make_unique<EditSelection>(ctrl, std::move(i), page, layer, view, Range(e->getSelectionBounds()),
                                           Range(e->getSnappedBounds()));
}

auto createFromFloatingElements(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view,
                                InsertionOrder elts) -> std::pair<std::unique_ptr<EditSelection>, Range> {
    xoj_assert(std::is_sorted(elts.begin(), elts.end()));
    auto [bounds, snappingBounds] = computeBoxes(elts);
    return std::make_pair(
            std::make_unique<EditSelection>(ctrl, std::move(elts), page, layer, view, bounds, snappingBounds), bounds);
}

auto createFromElementOnLayer(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view, const Element* e,
                              Element::Index pos) -> std::unique_ptr<EditSelection> {
    Document* doc = ctrl->getDocument();

    InsertionOrder i(1);
    i[0] = [&] {
        std::lock_guard lock(*doc);  // lock scope
        if (!layer) {
            layer = page->getSelectedLayer();
        }
        return layer->removeElementAt(e, pos);
    }();
    page->fireElementChanged(e);
    return std::make_unique<EditSelection>(ctrl, std::move(i), page, layer, view, Range(e->getSelectionBounds()),
                                           Range(e->getSnappedBounds()));
}

auto createFromElementOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, const Element* e,
                                    Element::Index pos) -> std::unique_ptr<EditSelection> {
    return createFromElementOnLayer(ctrl, page, nullptr, view, e, pos);
}

auto createFromElementsOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, InsertionOrderRef elts)
        -> std::unique_ptr<EditSelection> {
    xoj_assert(std::is_sorted(elts.begin(), elts.end()));
    Document* doc = ctrl->getDocument();
    Layer* layer = nullptr;
    auto ownedElts = [&] {
        std::lock_guard lock(*doc);  // lock scope
        layer = page->getSelectedLayer();
        return layer->removeElementsAt(elts);
    }();

    auto [bounds, snappingBounds] = computeBoxes(ownedElts);
    page->fireRangeChanged(bounds);

    return std::make_unique<EditSelection>(ctrl, std::move(ownedElts), page, layer, view, bounds, snappingBounds);
}

auto addElementFromActiveLayer(Control* ctrl, EditSelection* base, const Element* e, Element::Index pos)
        -> std::unique_ptr<EditSelection> {
    Document* doc = ctrl->getDocument();
    Layer* layer = base->getSourceLayer();
    auto ownedElem = [&] {
        std::lock_guard lock(*doc);  // lock scope
        return layer->removeElementAt(e, pos);
    }();
    pos = ownedElem.pos;
    const PageRef& page = base->getSourcePage();
    page->fireElementChanged(e);

    InsertionOrder elts = base->makeMoveEffective();
    xoj_assert(!elts.empty());
    xoj_assert(std::is_sorted(elts.begin(), elts.end()));
    /**
     * To sort out the proper Element::Index of the added element *e,  we need to imagine elts were added to the layer,
     * so that the index may need to be increased.
     * Explicitly, we need to insert (e, pos + n) at position n so that the resulting vector is still sorted. Figuring
     * out the value of n requires our own binary search (std::lower_bound won't work).
     */
    auto begin = elts.begin(), first = begin, last = elts.end();
    while (first != last) {
        auto it = std::next(first, std::distance(first, last) / 2);
        if (it->pos <= pos + std::distance(begin, it)) {
            first = std::next(it);
        } else {
            last = it;
        }
    }
    ownedElem.pos += std::distance(begin, first);
    elts.insert(first, std::move(ownedElem));
    xoj_assert(std::is_sorted(elts.begin(), elts.end()));

    auto [bounds, snappingBounds] = computeBoxes(elts);

    return std::make_unique<EditSelection>(ctrl, std::move(elts), page, layer, base->getView(), bounds, snappingBounds);
}

auto addElementsFromActiveLayer(Control* ctrl, EditSelection* base, const InsertionOrderRef& newElts)
        -> std::unique_ptr<EditSelection> {
    xoj_assert(std::is_sorted(newElts.begin(), newElts.end()));
    Document* doc = ctrl->getDocument();
    Layer* layer = base->getSourceLayer();
    auto ownedElts = [&] {  // lock scope
        std::lock_guard lock(*doc);
        return layer->removeElementsAt(newElts);
    }();

    auto [bounds, snappingBounds] = computeBoxes(ownedElts);
    const PageRef& page = base->getSourcePage();
    page->fireRangeChanged(bounds);

    InsertionOrder oldElts = base->makeMoveEffective();
    xoj_assert(std::is_sorted(oldElts.begin(), oldElts.end()));
    auto [oldBounds, oldSnappingBounds] = computeBoxes(oldElts);

    InsertionOrder newSelection;
    newSelection.reserve(oldElts.size() + newElts.size());
    /**
     * To sort out the proper Element::Indices, we need to imagine oldElts were added back to the layer, so that some of
     * newElts' would see their indices increase. A simple std::merge won't do. See comment in addElementFromActiveLayer
     */
    auto oldIt = oldElts.begin(), oldEnd = oldElts.end();
    std::ptrdiff_t shift = 0;  // number of elements from oldElts that have been added to newSelection

    for (auto newIt = ownedElts.begin(), newEnd = ownedElts.end(); newIt != newEnd;) {
        if (oldIt == oldEnd) {
            xoj_assert(shift == static_cast<std::ptrdiff_t>(oldElts.size()));
            for (; newIt != newEnd; ++newIt) {
                newSelection.emplace_back(std::move(newIt->e), newIt->pos + shift);
            }
            break;
        }

        if (oldIt->pos < newIt->pos + shift) {
            newSelection.emplace_back(std::move(*oldIt));
            ++oldIt;
            ++shift;
        } else {
            newSelection.emplace_back(std::move(newIt->e), newIt->pos + shift);
            ++newIt;
        }
    }
    std::move(oldIt, oldEnd, std::back_inserter(newSelection));
    xoj_assert(newSelection.size() == oldElts.size() + newElts.size());
    xoj_assert(std::is_sorted(newSelection.begin(), newSelection.end()));
    return std::make_unique<EditSelection>(ctrl, std::move(newSelection), page, layer, base->getView(),
                                           bounds.unite(oldBounds), snappingBounds.unite(oldSnappingBounds));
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

EditSelection::EditSelection(Control* ctrl, InsertionOrder elts, const PageRef& page, Layer* layer, XojPageView* view,
                             const Range& bounds, const Range& snappingBounds):
        snappedBounds(snappingBounds),
        btnWidth(getBtnWidth(ctrl)),
        sourcePage(page),
        sourceLayer(layer),
        view(view),
        undo(ctrl->getUndoRedoHandler()),
        snappingHandler(ctrl->getSettings()),
        document(ctrl->getDocument()) {
    snappingHandler.setPageRef(page);
    const Rectangle<double> frame = frameAround(bounds, 2. * this->btnWidth / view->getXournal()->getZoom());
    x = frame.x;
    y = frame.y;
    width = frame.width;
    height = frame.height;

    this->contents = std::make_unique<EditSelectionContents>(this->getRect(), this->snappedBounds, this->sourcePage,
                                                             this->sourceLayer, this->view);
    this->contents->replaceInsertionOrder(std::move(elts));
    this->document->addElementHolder(this);

    cairo_matrix_init_identity(&this->cmatrix);
    this->view->getXournal()->getCursor()->setRotationAngle(0);
    this->view->getXournal()->getCursor()->setMirror(false);
}


EditSelection::EditSelection(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view):
        snappedBounds(Rectangle<double>{}),
        btnWidth(getBtnWidth(ctrl)),
        sourcePage(page),
        sourceLayer(layer),
        view(view),
        undo(ctrl->getUndoRedoHandler()),
        snappingHandler(ctrl->getSettings()),
        document(ctrl->getDocument()) {
    snappingHandler.setPageRef(page);
    this->document->addElementHolder(this);
}

EditSelection::~EditSelection() {
    this->follower.reset();
    this->cancelDrag();  // before the elements go back to the layer
    this->edgePanHandler.cancel();
    finalizeSelection();
    this->document->removeElementHolder(this);
}

auto EditSelection::copyHeldElements(const Layer* layer) const -> InsertionOrder {
    // As finalizeSelection() does it
    const PageRef page = this->view->getPage();
    const Layer* target =
            page == this->sourcePage || page->getLayers().empty() ? this->sourceLayer : page->getSelectedLayer();
    InsertionOrder copies;
    if (layer != target) {
        return copies;
    }
    const SelectionTransform t = this->transform();
    for (const auto& [e, pos]: getInsertionOrder()) {
        auto copy = e->clone();
        t.apply(*copy);
        copies.emplace_back(std::move(copy), pos);
    }
    return copies;
}

/**
 * Finishes all pending changes, move the elements, scale the elements and add
 * them to new layer if any or to the old if no new layer
 */
void EditSelection::finalizeSelection() {
    // Letting go of the selection does not choose its page: the drag, or the keyboard, has done that
    XojPageView* v = this->view;
    if (this->droppedBesidePages) {  // Move back to original page and position
        this->droppedBesidePages = false;
        double ox = this->snappedBounds.x - this->x;
        double oy = this->snappedBounds.y - this->y;
        this->x = this->contents->getOriginalX();
        this->y = this->contents->getOriginalY();
        this->snappedBounds.x = this->x + ox;
        this->snappedBounds.y = this->y + oy;
        v = this->contents->getSourceView();

        PageRef page = v->getPage();
        Layer* layer = page->getSelectedLayer();
        // Create an Undo action to compensate - avoids Segfault/Freeze if the user presses undo after this happened
        this->contents->updateContent(this->getRect(), this->snappedBounds, this->rotation, layer, page, this->undo,
                                      CURSOR_SELECTION_MOVE);
    }


    this->view = v;

    // Locked from the moment the selection gives the elements up: a writer finds them in the one place or the other
    auto* doc = view->getXournal()->getControl()->getDocument();
    doc->lock();
    auto insertOrder = this->contents->makeMoveEffective(this->getRect(), this->snappedBounds, this->rotation);


    // The elements may no longer fit the selection's rectangle after the move: scaling can make them grow (a shape
    // regrows to fit its label). Collect their real bounds now, before ownership goes back to the layer.
    Range elementsRange;
    for (auto&& [e, index]: insertOrder) {
        elementsRange = elementsRange.unite(Range(e->getBoundingBox()));
    }

    Layer* destinationLayer = this->view->getPage()->getSelectedLayer();
    for (auto&& [e, index]: insertOrder) {
        if (index == Element::InvalidIndex) {
            // if the element didn't have a source layer (e.g, clipboard)
            destinationLayer->addElement(std::move(e));
        } else {
            destinationLayer->insertElement(std::move(e), index);
        }
    }
    elementsRange = elementsRange.unite(
            xoj::shape::rerouteBindings(*destinationLayer, xoj::shape::LayerBindingTargets(*destinationLayer)));
    doc->unlock();

    if (auto* xv = this->view->getXournal()) {
        xv->syncMediaAnimations();
    }

    // Calculate new clip region delta due to rotation:
    double addW =
            std::abs(this->width * cos(this->rotation)) + std::abs(this->height * sin(this->rotation)) - this->width;
    double addH =
            std::abs(this->width * sin(this->rotation)) + std::abs(this->height * cos(this->rotation)) - this->height;


    // Repaint the selection's own rectangle and wherever the elements actually ended up
    const Range selectionRange(this->x - addW / 2.0, this->y - addH / 2.0, this->x + this->width + addW / 2.0,
                               this->y + this->height + addH / 2.0);
    this->view->rerenderRange(selectionRange.unite(elementsRange));

    // This is needed if the selection not was 100% on a page
    this->view->getXournal()->repaintSelection(true);
}

auto EditSelection::transform() const -> SelectionTransform {
    return this->contents->transformFor(this->getRect(), this->snappedBounds, this->rotation);
}

auto EditSelection::makeMoveEffective() -> InsertionOrder {
    return contents->makeMoveEffective(this->getRect(), this->snappedBounds, this->rotation);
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

auto EditSelection::getOriginalXOnView() -> double { return this->contents->getOriginalX(); }

auto EditSelection::getOriginalYOnView() -> double { return this->contents->getOriginalY(); }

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
auto EditSelection::getSourcePage() const -> PageRef { return this->sourcePage; }

/**
 * Get the source layer (form where the Elements come)
 */
auto EditSelection::getSourceLayer() const -> Layer* { return this->sourceLayer; }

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

auto EditSelection::setTextAlignment(TextAlignment::Value alignment) -> UndoActionPtr {
    return this->contents->setTextAlignment(alignment);
}

auto EditSelection::setTextJustify(bool justify) -> UndoActionPtr { return this->contents->setTextJustify(justify); }

auto EditSelection::setTextBold(bool bold) -> UndoActionPtr { return this->contents->setTextBold(bold); }

auto EditSelection::setTextItalic(bool italic) -> UndoActionPtr { return this->contents->setTextItalic(italic); }

auto EditSelection::setTextInlineAttribute(Text::InlineAttribute attribute, bool enabled) -> UndoActionPtr {
    return this->contents->setTextInlineAttribute(attribute, enabled);
}

auto EditSelection::setTextFontFamily(const std::string& family) -> UndoActionPtr {
    return this->contents->setTextFontFamily(family);
}

auto EditSelection::setTextFontSize(double size) -> UndoActionPtr { return this->contents->setTextFontSize(size); }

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

/**
 * Fills de undo item if the selection is deleted
 * the selection is cleared after
 */
void EditSelection::fillUndoItem(DeleteUndoAction* undo) { this->contents->fillUndoItem(undo); }

/**
 * Add an element to this selection
 *
 */
void EditSelection::addElement(ElementPtr eOwned, Element::Index order) {
    this->contents->addElement(std::move(eOwned), order);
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

/**
 * Returns the insert order of this selection
 */
auto EditSelection::getInsertionOrder() const -> const InsertionOrder& { return this->contents->getInsertionOrder(); }

auto EditSelection::rearrangeInsertionOrder(const OrderChange change) -> UndoActionPtr {
    InsertionOrder orderOwned = this->contents->stealInsertionOrder();
    auto oldOrd = refInsertionOrder(orderOwned);
    std::string desc = _("Arrange");
    switch (change) {
        case OrderChange::BringToFront:
            for (auto& [_, i]: orderOwned) {
                i = std::numeric_limits<Element::Index>::max();
            }
            break;
        case OrderChange::BringForward:
            // Set indices of elements to range from [max(indices) + 1, max(indices) + 1 + num elements)
            if (!orderOwned.empty()) {
                Element::Index i = orderOwned.back().pos + 1;
                for (auto& [_, pos]: orderOwned) {
                    pos = i++;
                }
            }
            desc = _("Bring forward");
            break;
        case OrderChange::SendBackward:
            // Set indices of elements to range from [min(indices) - 1, min(indices) + num elements - 1)
            if (!orderOwned.empty()) {
                Element::Index i = orderOwned.front().pos;
                i = i > 0 ? i - 1 : 0;
                for (auto& [_, pos]: orderOwned) {
                    pos = i++;
                }
            }
            desc = _("Send backward");
            break;
        case OrderChange::SendToBack:
            Element::Index i = 0;
            for (auto& [_, pos]: orderOwned) {
                pos = i++;
            }
            desc = _("Send to back");
            break;
    }


    auto newOrd = refInsertionOrder(orderOwned);
    this->contents->replaceInsertionOrder(std::move(orderOwned));
    PageRef page = this->view->getPage();

    return std::make_unique<ArrangeUndoAction>(page, page->getSelectedLayer(), desc, std::move(oldOrd),
                                               std::move(newOrd));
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

    // A click which drags nothing leaves it as it was dropped before
    if (this->mouseDownType == CURSOR_SELECTION_MOVE && this->dragStart &&
        (this->view != this->dragStart->view || this->x != this->dragStart->x || this->y != this->dragStart->y)) {
        this->droppedBesidePages = getPageViewUnderCursor() == nullptr;
    }

    PageRef page = this->view->getPage();
    Layer* layer = page->getSelectedLayer();
    this->rotation = snappingHandler.snapAngle(this->rotation, false);

    this->sourcePage = page;
    this->sourceLayer = layer;

    this->contents->updateContent(this->getRect(), this->snappedBounds, this->rotation, layer, page, this->undo,
                                  this->mouseDownType);

    this->dragStart.reset();
    this->mouseDownType = CURSOR_SELECTION_NONE;
    this->pressedHandle.reset();
    this->follower.reset();

    const bool wasEdgePanning = this->isEdgePanning();
    this->setEdgePan(false);
    updateMatrix();
    if (wasEdgePanning) {
        this->ensureWithinVisibleArea();
    }
    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        this->bake();  // the move is done: the element's coordinates are the page's again
    }
}

void EditSelection::mouseDown(CursorSelectionType type, double x, double y) {
    double zoom = this->view->getXournal()->getZoom();

    // None can be live (a release or a cancel ends the previous gesture), but never drop one unreverted
    this->cancelDrag();

    this->mouseDownType = type;
    this->view->getXournal()->getCursor()->setMouseSelectionType(type);
    if (type != CURSOR_SELECTION_NONE && type != CURSOR_SELECTION_HANDLE) {
        this->dragStart =
                DragStart{this->view, this->x, this->y, this->width, this->height, this->rotation, this->snappedBounds};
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
    } else if (type != CURSOR_SELECTION_NONE && this->sourceLayer && this->contents) {
        auto* doc = this->view->getXournal()->getControl()->getDocument();
        auto selectedView = this->getElementsView();
        std::vector<const Element*> selectedPtrs(selectedView.begin(), selectedView.end());
        std::shared_lock lock(*doc);
        auto bf = std::make_unique<BindingFollower>(*this->sourceLayer, selectedPtrs);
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

        // snap this corner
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
            this->setEdgePan(true);
        } else {
            this->edgePanInhibitNext = false;
        }
    } else if (this->mouseDownType == CURSOR_SELECTION_HANDLE) {
        if (this->handleDrag) {
            // The page range to repaint only matters for what is on the page: the dragged element is not (it is in the
            // selection, repainted below)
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

            const auto labelled = this->labelledClosedShapes();
            const auto transformAt = [&](double cand) {
                auto [nb, nsb] = this->scaledBounds(xSide ? cand : 1.0, ySide ? cand : 1.0, xSide == -1, ySide == -1);
                return this->contents->transformFor(nb, nsb, this->rotation);
            };
            f = clampScaleForLabels(labelled, f, transformAt);

            scaleShift(xSide ? f : 1, ySide ? f : 1, xSide == -1, ySide == -1, false);

            // in each case first scale without snapping consideration then snap
            // take care that wSnap and hSnap are not too small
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
            f = clampScaleForLabels(labelled, f, transformAt);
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
        if (this->view->getPage() == this->sourcePage) {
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

auto EditSelection::labelledClosedShapes() const -> std::vector<const Shape*> {
    std::vector<const Shape*> out;
    if (!this->contents) {
        return out;
    }
    for (const auto& [e, _]: this->contents->getInsertionOrder()) {
        if (e->getType() == ELEMENT_SHAPE) {
            const auto* s = static_cast<const Shape*>(e.get());
            if (s->isClosed() && s->getLabel()) {
                out.push_back(s);
            }
        }
    }
    return out;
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
        if (this->view->getPage() != this->sourcePage) {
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
    // clone elements in the insert order
    auto const& orig = getInsertionOrder();
    InsertionOrder clonedInsertionOrder;
    clonedInsertionOrder.reserve(orig.size());
    for (const auto& [e, index]: orig) {
        clonedInsertionOrder.emplace_back(e->clone(), index);
    }
    // The clones stay next to the originals: they must not share their shape ids, and a cloned arrow is bound to the
    // cloned target, never to the original one
    std::vector<Element*> clones;
    clones.reserve(clonedInsertionOrder.size());
    for (auto& [e, index]: clonedInsertionOrder) {
        clones.push_back(e.get());
    }
    xoj::shape::remapIds(clones);

    // apply transformations and add to layer
    finalizeSelection();

    // restore insert order
    contents->replaceInsertionOrder(std::move(clonedInsertionOrder));

    // add undo action
    PageRef page = this->view->getPage();
    Layer* layer = page->getSelectedLayer();
    undo->addUndoAction(std::make_unique<InsertsUndoAction>(page, layer, getElementsView().clone()));

    if (auto* xv = this->view->getXournal()) {
        xv->syncMediaAnimations();
    }
}

/**
 * If the selection should moved (or rescaled)
 */
auto EditSelection::isMoving() const -> bool { return this->mouseDownType != CURSOR_SELECTION_NONE; }

auto EditSelection::getSingleElement() const -> Element* {
    if (!this->contents) {
        return nullptr;
    }
    const auto& order = this->contents->getInsertionOrder();
    return order.size() == 1 ? order.front().e.get() : nullptr;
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
        repaint = drag->cancel();
    } else {
        // A move, resize or rotation: the frame goes back to where it was pressed, on the page it was pressed on
        this->restoreBindingFollower();
        this->setEdgePan(false);
        this->view = this->dragStart->view;
        this->x = this->dragStart->x;
        this->y = this->dragStart->y;
        this->width = this->dragStart->width;
        this->height = this->dragStart->height;
        this->rotation = this->dragStart->rotation;
        this->snappedBounds = this->dragStart->snappedBounds;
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

    // What was moved or scaled before goes into the element first: the drag works on its own coordinates, and the
    // handles are listed from there
    this->bake();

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
    if (!layer) {
        return;
    }
    const HandleDragContext ctx{*this->view->getXournal()->getControl(), *this->view, this->getSourcePage(), *layer,
                                zoom};
    this->handleDrag = interaction.beginHandleDrag(*e, *this->pressedHandle, ctx);
    if (!this->handleDrag) {
        this->pressedHandle.reset();
    }
}

void EditSelection::finishHandleDrag(xoj::interaction::DragModifiers mods) {
    if (!this->handleDrag) {
        return;
    }
    const auto drag = std::move(this->handleDrag);
    xoj::interaction::HandleDragResult result = drag->finish(mods);
    this->refreshFrame();
    if (result.undo) {
        this->undo->addUndoAction(std::move(result.undo));
    }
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
    this->bake();
    const double zoom = this->view->getXournal()->getZoom();
    const HandleDragContext ctx{*this->view->getXournal()->getControl(), *this->view, this->getSourcePage(), *layer,
                                zoom};
    HandleDragResult result = interactionFor(*e).removeHandle(*e, handle, ctx);
    if (!result.undo) {
        return false;
    }
    this->refreshFrame();
    this->hoveredHandle = CURSOR_SELECTION_NONE;
    this->hoveredElementHandle.reset();
    this->undo->addUndoAction(std::move(result.undo));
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
    const auto frameHandles = this->getFrameHandles(*e);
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
    const auto frameHandles = this->getFrameHandles(*e);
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

void EditSelection::bake() {
    if (!this->contents) {
        return;
    }
    this->contents->applyTransform(this->getRect(), this->snappedBounds, this->rotation);
    this->refreshFrame();
}

void EditSelection::refreshFrame() {
    if (!this->contents) {
        return;
    }
    Range bounds;
    Range snapping;
    for (const auto& [e, _]: this->contents->getInsertionOrder()) {
        bounds = bounds.unite(Range(e->getSelectionBounds()));
        snapping = snapping.unite(Range(e->getSnappedBounds()));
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
    // As EditSelectionContents::paint draws the elements: from their original bounds to the current frame
    const Rectangle<double> orig = this->contents->getOriginalBounds();
    const double fx = orig.width != 0.0 ? this->width / orig.width : 1.0;
    const double fy = orig.height != 0.0 ? this->height / orig.height : 1.0;
    return {this->x + (p.x - orig.x) * fx, this->y + (p.y - orig.y) * fy};
}

auto EditSelection::fromFrame(xoj::util::Point<double> p) const -> xoj::util::Point<double> {
    const Rectangle<double> orig = this->contents->getOriginalBounds();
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
    const Element* e = this->getSingleElement();
    if (!e) {
        return CURSOR_SELECTION_NONE;
    }
    const HitContext ctx{zoom, this->view->getXournal()->getControl()->getToolHandler()->getToolType(),
                         HitPurpose::Pick};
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
        if (overlapsPage()) {
            this->droppedBesidePages = false;  // brought back
        }
        this->sourcePage = this->view->getPage();
        this->sourceLayer = this->sourcePage->getSelectedLayer();
        this->contents->updateContent(this->getRect(), this->snappedBounds, this->rotation, this->sourceLayer,
                                      this->sourcePage, this->undo, CURSOR_SELECTION_MOVE);
        if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
            this->bake();
        }
        if (!this->follower) {
            this->syncBindingFollowersNow();
        }
    }

    if (repaint) {
        this->view->getXournal()->repaintSelection();
    }
}

bool EditSelection::scaleSelection(double factor) {
    if (!std::isfinite(factor) || factor <= 0.0 || factor == 1.0 || this->width == 0.0 || this->height == 0.0) {
        return false;
    }

    const double zoom = this->view->getXournal()->getZoom();
    const double minimumSize = MINPIXSIZE / zoom;
    if (factor < 1.0) {
        const double smallestDimension = std::min(std::abs(this->width), std::abs(this->height));
        factor = std::min(1.0, std::max(factor, minimumSize / smallestDimension));
        const auto labelled = this->labelledClosedShapes();
        factor = clampScaleForLabels(labelled, factor, [&](double cand) {
            const double centerX = this->snappedBounds.x + this->snappedBounds.width / 2.0;
            const double centerY = this->snappedBounds.y + this->snappedBounds.height / 2.0;
            auto [nb, nsb] = this->scaledBounds(cand, cand, false, false);
            const double dx = centerX - (nsb.x + nsb.width / 2.0);
            const double dy = centerY - (nsb.y + nsb.height / 2.0);
            nb.x += dx;
            nb.y += dy;
            nsb.x += dx;
            nsb.y += dy;
            return this->contents->transformFor(nb, nsb, this->rotation);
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

    PageRef page = this->view->getPage();
    this->contents->updateContent(this->getRect(), this->snappedBounds, this->rotation, page->getSelectedLayer(), page,
                                  this->undo, CURSOR_SELECTION_NONE);
    if (this->getSelectionLook() == xoj::interaction::SelectionLook::Handles) {
        this->bake();
    }
    if (!this->follower) {
        this->syncBindingFollowersNow();
    }
    return true;
}

void EditSelection::updateBindingFollower() {
    if (!this->follower || this->follower->empty()) {
        return;
    }
    auto* doc = this->view->getXournal()->getControl()->getDocument();
    Range changed;
    {
        std::unique_lock<Document> lock(*doc);
        changed = this->follower->update(this->transform());
    }
    if (changed.isValid()) {
        if (XojPageView* srcView = this->getSourceView()) {
            srcView->rerenderRange(changed);
        } else if (this->sourcePage) {
            this->sourcePage->fireRangeChanged(changed);
        }
    }
}

void EditSelection::restoreBindingFollower() {
    if (!this->follower || this->follower->empty()) {
        return;
    }
    auto* doc = this->view->getXournal()->getControl()->getDocument();
    Range changed;
    {
        std::unique_lock<Document> lock(*doc);
        changed = this->follower->restore();
    }
    if (changed.isValid()) {
        if (XojPageView* srcView = this->getSourceView()) {
            srcView->rerenderRange(changed);
        } else if (this->sourcePage) {
            this->sourcePage->fireRangeChanged(changed);
        }
    }
}

void EditSelection::syncBindingFollowersNow() {
    if (!this->sourceLayer || !this->contents || !this->view || this->view->getPage() != this->sourcePage) {
        return;
    }
    auto* doc = this->view->getXournal()->getControl()->getDocument();
    auto selectedView = this->getElementsView();
    std::vector<const Element*> selectedPtrs(selectedView.begin(), selectedView.end());
    Range changed;
    {
        std::unique_lock<Document> lock(*doc);
        BindingFollower temp(*this->sourceLayer, selectedPtrs);
        if (!temp.empty()) {
            changed = temp.update(this->transform());
        }
    }
    if (changed.isValid()) {
        if (XojPageView* srcView = this->getSourceView()) {
            srcView->rerenderRange(changed);
        } else if (this->sourcePage) {
            this->sourcePage->fireRangeChanged(changed);
        }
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
    return rg;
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
    double x = this->x;
    double y = this->y;


    if (std::abs(this->rotation) > std::numeric_limits<double>::epsilon()) {
        this->rotation = snappingHandler.snapAngle(this->rotation, false);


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
    const bool isResizing =
            this->mouseDownType == CURSOR_SELECTION_TOP || this->mouseDownType == CURSOR_SELECTION_BOTTOM ||
            this->mouseDownType == CURSOR_SELECTION_LEFT || this->mouseDownType == CURSOR_SELECTION_RIGHT ||
            this->mouseDownType == CURSOR_SELECTION_TOP_LEFT || this->mouseDownType == CURSOR_SELECTION_TOP_RIGHT ||
            this->mouseDownType == CURSOR_SELECTION_BOTTOM_LEFT || this->mouseDownType == CURSOR_SELECTION_BOTTOM_RIGHT;
    this->contents->paint(cr, x, y, this->rotation, this->width, this->height, zoom, isResizing, grid);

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

    ToolHandler* toolHandler = view->getXournal()->getControl()->getToolHandler();
    if (!toolHandler->activeCanvasTool().pansView()) {
        this->paintHandles(cr, layout);
    }
}

void EditSelection::paintHandlesLook(cairo_t* cr, double zoom) const {
    const Element* e = this->getSingleElement();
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

    out.writeInt(static_cast<int>(this->getInsertionOrder().size()));
    // A copied arrow keeps its bindings to the shapes that are copied with it: the others are dormant for the copy
    std::vector<const Element*> copied;
    for (const Element* e: this->getElementsView()) {
        copied.push_back(e);
    }
    const xoj::shape::ElementBindingTargets targets(copied);
    for (const Element* e: copied) {
        if (e->getType() == ELEMENT_SHAPE && !static_cast<const Shape*>(e)->isClosed()) {
            // The selection itself keeps its bindings: only the copy loses them
            auto clone = e->clone();
            auto* shape = static_cast<Shape*>(clone.get());
            xoj::shape::dropDormant({shape}, targets);
            shape->serialize(out);
        } else {
            e->serialize(out);
        }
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

    this->contents =
            std::make_unique<EditSelectionContents>(xoj::util::Rectangle<double>(), xoj::util::Rectangle<double>(),
                                                    this->sourcePage, this->sourceLayer, this->view);
    this->contents->readSerialized(in);

    in.endObject();
}
