/*
 * Xournal++
 *
 * A selection for editing, every selection (Rect, Lasso...) is
 * converted to this one if the selection is finished
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <array>
#include <cstddef>   // for size_t
#include <memory>    // for unique_ptr
#include <optional>  // for optional
#include <string>
#include <utility>  // for pair
#include <vector>   // for vector

#include <cairo.h>  // for cairo_t, cairo_matrix_t

#include "control/interaction/ElementInteraction.h"  // for SelectionLook, ElementHandle
#include "gui/widgets/TileSnap.h"                    // for DeviceGrid
#include "model/Element.h"                           // for Element, Element::Index
#include "model/ElementContainer.h"                  // for ElementContainer
#include "model/ElementHolder.h"                     // for ElementHolder
#include "model/ElementInsertionPosition.h"          // for InsertionOrder
#include "model/PageRef.h"                           // for PageRef
#include "model/Text.h"                              // for Text::InlineAttribute
#include "model/TextAlignment.h"                     // for TextAlignment
#include "undo/UndoAction.h"                         // for UndoAction (ptr only)
#include "util/Color.h"                              // for Color
#include "util/Point.h"
#include "util/PointerContainerView.h"  // for PointerContainerView
#include "util/Range.h"
#include "util/Rectangle.h"                 // for Rectangle
#include "util/raii/GSourceURef.h"          // for GSourceURef
#include "util/serializing/Serializable.h"  // for Serializable

#include "CursorSelectionType.h"     // for CursorSelectionType, CURS...
#include "SelectionHandles.h"        // for Layout
#include "SelectionTransform.h"      // for SelectionTransform
#include "SnapToGridInputHandler.h"  // for SnapToGridInputHandler

class BindingFollower;

class UndoRedoHandler;
class Layer;
class XojPageView;
class Selection;
class EditSelectionContents;
class DeleteUndoAction;
class LineStyle;
class ObjectInputStream;
class ObjectOutputStream;
class XojFont;


namespace xoj::stylebar {
struct StyleEdit;
struct StyleApplyContext;
}  // namespace xoj::stylebar
class Document;
class EditSelection;
struct KeyEvent;

namespace SelectionFactory {
auto createFromFloatingElement(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view, ElementPtr e,
                               Element::Index pos = std::numeric_limits<Element::Index>::max())
        -> std::unique_ptr<EditSelection>;
auto createFromFloatingElements(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view,
                                InsertionOrder elts)  //
        -> std::pair<std::unique_ptr<EditSelection>, Range>;
auto createFromElementOnLayer(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view, const Element* e,
                              Element::Index pos = Element::InvalidIndex)  //
        -> std::unique_ptr<EditSelection>;
auto createFromElementOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, const Element* e,
                                    Element::Index pos = Element::InvalidIndex)  //
        -> std::unique_ptr<EditSelection>;
auto createFromElementsOnActiveLayer(Control* ctrl, const PageRef& page, XojPageView* view, InsertionOrderRef elts)
        -> std::unique_ptr<EditSelection>;
/**
 * @brief Creates a new instance containing base->getElements() and *e. The content of *base is cleared but *base is not
 * destroyed.
 */
auto addElementFromActiveLayer(Control* ctrl, EditSelection* base, const Element* e, Element::Index pos)
        -> std::unique_ptr<EditSelection>;
/**
 * @brief Creates a new instance containing base->getElements() and the content of elts. The content of *base is cleared
 * but *base is not destroyed.
 */
auto addElementsFromActiveLayer(Control* ctrl, EditSelection* base, const InsertionOrderRef& elts)
        -> std::unique_ptr<EditSelection>;
};  // namespace SelectionFactory

class EditSelection: public ElementContainer, public Serializable, public ElementHolder {
public:
    EditSelection(Control* ctrl, InsertionOrder elts, const PageRef& page, Layer* layer, XojPageView* view,
                  const Range& bounds, const Range& snappingBounds);

    /// Construct an empty selection
    EditSelection(Control* ctrl, const PageRef& page, Layer* layer, XojPageView* view);

    ~EditSelection() override;

    /// The selected elements are on no layer until the selection ends: as shown, on the layer they would go to
    InsertionOrder copyHeldElements(const Layer* layer) const override;

public:
    /**
     * get the X coordinate relative to the provided view (getView())
     * in document coordinates
     */
    double getXOnView() const;

    /**
     * Get the Y coordinate relative to the provided view (getView())
     * in document coordinates
     */
    double getYOnView() const;

    /**
     * @return The original X coordinates of the provided view in document
     * coordinates.
     */
    double getOriginalXOnView();

    /**
     * @return The original Y coordinates of the provided view in document
     * coordinates.
     */
    double getOriginalYOnView();

    /**
     * Get the width in document coordinates (multiple with zoom)
     */
    double getWidth() const;

    /**
     * Get the height in document coordinates (multiple with zoom)
     */
    double getHeight() const;

    /**
     * Get the bounding rectangle in document coordinates (multiple with zoom)
     */
    xoj::util::Rectangle<double> getRect() const;

    /**
     * gets the minimal bounding box containing all elements of the selection used for e.g. grid snapping
     */
    xoj::util::Rectangle<double> getSnappedBounds() const;

    /**
     * get the original bounding rectangle in document coordinates
     */
    xoj::util::Rectangle<double> getOriginalBounds() const;

    /**
     * Get the rotation angle of the selection
     */
    double getRotation() const;

    /**
     * Get the source page (where the selection was done)
     */
    PageRef getSourcePage() const;

    /**
     * Get the source layer (form where the Elements come)
     */
    Layer* getSourceLayer() const;

    inline XojPageView* getView() const { return view; }
    XojPageView* getSourceView() const;

public:
    /**
     * Sets the tool size for pen or eraser, returns an undo action
     * (or nullptr if nothing is done)
     */
    UndoActionPtr setSize(double thicknessPen, double thicknessHighlighter, double thicknessEraser,
                          double thicknessShape);

    /**
     * Set the line style of all strokes, return an undo action
     * (Or nullptr if nothing done)
     */
    UndoActionPtr setLineStyle(LineStyle style);

    /**
     * Set the color of all elements, return an undo action
     * (Or nullptr if nothing done, e.g. because there is only an image)
     */
    UndoActionPtr setColor(Color color);

    /**
     * Sets the font of all containing text elements, return an undo action
     * (or nullptr if there are no Text elements)
     */
    UndoActionPtr setFont(const XojFont& font);

    /**
     * Fills the undo item if the selection is deleted
     * the selection is cleared after
     */
    void fillUndoItem(DeleteUndoAction* undo);

    /**
     * Fills the stroke, return an undo action
     * (Or nullptr if nothing done, e.g. because there is only an image)
     */
    UndoActionPtr setFill(int alphaPen, int alphaHighligther, int alphaShape);

    /**
     * Applies a change of the shape style row to the shapes of the selection: one undo step for all of them, which is
     * added to the undo history here. The other elements are untouched.
     * The frame of the selection is NOT resized: when this returns true, the caller rebuilds the selection (see
     * UndoRedoController::reselect), as the shapes may have grown (width, heads).
     * @return whether a shape changed
     */

    /**
     * Applies a change of the style bar to every element it concerns (see EditSelectionContents::applyStyleEdit), as
     * one undo step added to the undo history here. The order change of the edit is not handled (use
     * rearrangeInsertionOrder). The frame is NOT resized: when this returns true, the caller rebuilds the selection
     * (see UndoRedoController::reselect).
     * @return whether an element changed
     */
    [[nodiscard]] bool applyStyleEdit(const xoj::stylebar::StyleEdit& edit,
                                      const xoj::stylebar::StyleApplyContext& ctx);

    /// Makes every element a link to `target`, or none of them (nullptr), as one undo step added to the undo history
    /// here. Returns whether something changed.
    bool setLink(const LinkTargetPtr& target);
    /// The link all of the elements have, or nothing if they differ
    std::optional<LinkTargetPtr> getLink() const;
    /// The link of the selected element at a position in page coordinates of the view. Next to an element, but still in
    /// the frame, it is the link they all have.
    LinkTargetPtr getLinkAt(double x, double y) const;

    /**
     * Whole-box formatting of all the text boxes of the selection, one undo action for all of them (or nullptr if
     * there is none, or if nothing changes). Same convention as setFont: the caller adds the undo action.
     * Superscript and subscript exclude each other.
     */
    UndoActionPtr setTextAlignment(TextAlignment::Value alignment);
    UndoActionPtr setTextJustify(bool justify);
    UndoActionPtr setTextBold(bool bold);
    UndoActionPtr setTextItalic(bool italic);
    UndoActionPtr setTextInlineAttribute(Text::InlineAttribute attribute, bool enabled);
    UndoActionPtr setTextFontFamily(const std::string& family);
    UndoActionPtr setTextFontSize(double size);

public:
    /**
     * Add an element to the this selection
     * @param pos: specifies the index of the element from the source layer,
     * in case we want to replace it back where it came from.
     */
    void addElement(ElementPtr e, Element::Index pos);

    /**
     * Returns all containing elements of this selection
     */
    auto getElementsView() const -> xoj::util::PointerContainerView<std::vector<Element*>>;

    void forEachElement(std::function<void(const Element*)> f) const override;

    /**
     * Returns the insert order of this selection
     */
    auto getInsertionOrder() const -> InsertionOrder const&;

    enum class OrderChange {
        BringToFront,
        BringForward,
        SendBackward,
        SendToBack,
    };

    static constexpr std::array<std::string_view, 4> orderChangeNames{"bringToFront", "bringForward", "sendBackward",
                                                                      "sendToBack"};
    static constexpr std::array<OrderChange, 4> allChanges = {OrderChange::BringToFront, OrderChange::BringForward,
                                                              OrderChange::SendBackward, OrderChange::SendToBack};

    static constexpr auto orderChangeToString(const OrderChange change) -> std::string_view {
        return orderChangeNames.at(static_cast<size_t>(change));
    }

    /**
     * Change the insert order of this selection.
     */
    auto rearrangeInsertionOrder(const OrderChange change) -> UndoActionPtr;

    /**
     * Finish the current movement
     * (should be called in the mouse-button-released event handler)
     * @param mods the modifiers held at the release; only a handle drag reads them (see HandleDrag::finish)
     */
    void mouseUp(xoj::interaction::DragModifiers mods = {});

    /**
     * Move the selection
     */
    void moveSelection(double dx, double dy, bool addMoveUndo = false, bool repaint = true);

    /**
     * Scale the selection around its center and add an undo action.
     *
     * @param factor uniform scale factor; values below one shrink the selection
     */
    bool scaleSelection(double factor);

    /**
     * Get the cursor type for the current position (if 0 then the default cursor should be used)
     */
    CursorSelectionType getSelectionTypeForPos(double x, double y, double zoom);

    /**
     * Paints the selection to cr, with the given zoom factor. The coordinates of cr
     * should be relative to the provided view by getView() (use translateEvent())
     */
    void paint(cairo_t* cr, double zoom, const xoj::view::DeviceGrid& grid = {});
    void invalidateRenderBuffer();
    bool hasPendingRescale() const;

    /**
     * Gets the selection's bounding box in view coordinates. This takes document zoom
     * and selection rotation into account.
     */
    auto getBoundingBoxInView() const -> xoj::util::Rectangle<double>;

    /// Selection bounding box including interactive handles and antialias padding, in layout pixel coordinates.
    auto getPaintBoundsInView() const -> Range;

    /**
     * If the selection is outside the visible area correct the coordinates
     */
    void ensureWithinVisibleArea();

public:
    /**
     * Handles mouse input for moving and resizing, in pixel-coordinates relative to "view"
     */
    void mouseDown(CursorSelectionType type, double x, double y);

    /**
     * Handles mouse input for moving and resizing, in pixel-coordinates relative to "view"
     */
    void mouseMove(double x, double y, bool alt, bool shift, bool ctrl = false);

    bool onModifierKeyEvent(const KeyEvent& event, bool pressed);

    /**
     * If the user is currently moving the selection.
     */
    bool isMoving() const;

    /// How the selection is drawn and grabbed: the look of its single element's interaction, Frame for several
    xoj::interaction::SelectionLook getSelectionLook() const;

    /// The element handle pressed by the current CURSOR_SELECTION_HANDLE gesture (in the element's own coordinates,
    /// as its interaction's handles() lists it); nullopt outside such a gesture
    const std::optional<xoj::interaction::ElementHandle>& getPressedHandle() const;

    /// Whether a handle drag of the single element is running (between its press and release)
    bool hasHandleDrag() const;

    /**
     * Takes back the running drag (move, resize, rotation or one of an element's own handles): everything is as it was
     * at the press. The selection stays.
     * @return false if no drag was running
     */
    bool cancelDrag();

    /**
     * Removes the element handle at (x, y) in view pixels if the element's interaction supports removing it (e.g. a
     * bend point on a double-click). Cancels any running handle drag first. Returns true if a handle was removed.
     */
    bool removeHandleAt(double x, double y);

    /**
     * Removes the currently hovered element handle if the element's interaction supports removing it (e.g. pressing
     * Delete while hovering a bend point). Cancels any running handle drag first. Returns true if a handle was removed.
     */
    bool removeHoveredHandle();

    void copySelection();

public:
    XojPageView* getView();

public:
    // Serialize interface
    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;


    /// The affine transform that finalising the selection will apply to its elements
    auto transform() const -> SelectionTransform;

    /// Applies the transformation to the selected elements, empties the selection and return the modified elements
    InsertionOrder makeMoveEffective();

    /// Collects followers for a one-shot move/scale/replace when no mouse drag follower is active.
    void syncBindingFollowersNow();

private:
    /// Positions of the selection look's handles for the given zoom (view pixels, selection frame before rotation)
    SelectionHandles::Layout getHandleLayout(double zoom) const;

    /// The element of a selection of one element; nullptr otherwise
    Element* getSingleElement() const;

    /**
     * Applies the pending move, scale and rotation to the elements, which stay in the selection, and makes the frame
     * the elements' own. After it the elements' coordinates are the page's, so what is drawn at a handle is exactly at
     * the point. Records nothing: the undo actions of the gestures that made the transformation were added when they
     * ended. Done before a handle drag and after every gesture of a selection with the Handles look.
     */
    void bake();

    /// Takes the frame (position, size, bounds for snapping) from the elements as they are, with nothing pending
    void refreshFrame();

    /// Starts the handle drag of the press at (x, y), in view pixels; leaves handleDrag empty if there is none
    void beginHandleDrag(double x, double y, double zoom);

    /// Ends the running handle drag at the release: its undo step, the frame and the repaint
    void finishHandleDrag(xoj::interaction::DragModifiers mods);

    /// Removes a specific handle of the single element via its interaction, recording undo and repainting
    bool removeElementHandle(const xoj::interaction::ElementHandle& handle);

    /// Maps a point of the elements (page coordinates as they are stored) to the selection frame before rotation, as
    /// the contents are painted: through the pending move and scale. fromFrame is the inverse.
    xoj::util::Point<double> toFrame(xoj::util::Point<double> p) const;
    xoj::util::Point<double> fromFrame(xoj::util::Point<double> p) const;

    /// The single element's handles, mapped with toFrame (Handles look)
    std::vector<xoj::interaction::ElementHandle> getFrameHandles(const Element& e) const;

    /**
     * What a pointer at (x, y), view pixels in the selection frame before rotation, is on with the Handles look: an
     * element handle (its index in getFrameHandles in `handle`), the element itself (MOVE) or
     * nothing (NONE: the press goes to the page)
     */
    CursorSelectionType getHandlesLookTypeAt(double x, double y, double zoom, std::optional<std::size_t>& handle) const;

    /// Paints the Handles look: the element's handle dots, no box
    void paintHandlesLook(cairo_t* cr, double zoom) const;

    /// Draws the resize and rotate handles
    void paintHandles(cairo_t* cr, const SelectionHandles::Layout& layout) const;

    /// Remembers which handle the pointer is on (highlighted when painted), repaints on change. `elementHandle` is the
    /// index of the element handle for CURSOR_SELECTION_HANDLE.
    void setHoveredHandle(CursorSelectionType type, std::optional<std::size_t> elementHandle = std::nullopt);


    /**
     * Finishes all pending changes, move the elements, scale the elements and add
     * them to new layer if any or to the old if no new layer
     */
    void finalizeSelection();

    /**
     * Gets the PageView under the cursor
     */
    XojPageView* getPageViewUnderCursor();

    /// Whether any of the selection lies on the page of its view
    bool overlapsPage() const;

    /// The other page which a move by (dx, dy) without a pointer has brought the selection to, or nullptr
    XojPageView* getPageViewMovedTo(double dx, double dy) const;

    /**
     * Translate all coordinates which are relative to the current view to the new view,
     * and set the attribute view to the new view
     */
    void translateToView(XojPageView* v);

    /**
     * Updates rotation matrix
     */
    void updateMatrix();

    /**
     * scales and shifts to update bounding boxes
     */
    void scaleShift(double fx, double fy, bool changeLeft, bool changeTop, bool repaint = true);

    /// Computes the (bounds, snappedBounds) that scaleShift(fx, fy, changeLeft, changeTop) would produce without
    /// mutating the selection.
    auto scaledBounds(double fx, double fy, bool changeLeft, bool changeTop) const
            -> std::pair<xoj::util::Rectangle<double>, xoj::util::Rectangle<double>>;

    /// Collects all closed shapes with a label in this selection (for resize clamping).
    auto labelledClosedShapes() const -> std::vector<const Shape*>;

    /// Updates followers bound to selected closed shapes against the current transform.
    void updateBindingFollower();

    /// Restores followers to their press-time points (when the selection leaves the source page).
    void restoreBindingFollower();

    /**
     * Set edge panning signal.
     */
    void setEdgePan(bool edgePan);

    /**
     * Whether the edge pan signal is set.
     */
    bool isEdgePanning() const;

    static bool handleEdgePan(EditSelection* self);

private:  // DATA
    /**
     * The position (and rotation) relative to the current view
     */
    double x{};
    double y{};
    double rotation = 0;

    /**
     * Use to translate to rotated selection
     */
    cairo_matrix_t cmatrix{};

    /**
     * The size, including the padding and frame
     */
    double width{};
    double height{};

    /**
     * The size and dimensions for snapping
     */
    xoj::util::Rectangle<double> snappedBounds{};


    /**
     * Mouse coordinates for moving / resizing
     */
    CursorSelectionType mouseDownType = CURSOR_SELECTION_NONE;

    /// The handle under the pointer, painted highlighted
    CursorSelectionType hoveredHandle = CURSOR_SELECTION_NONE;
    /// The element handle under the pointer (Handles look), painted highlighted
    std::optional<std::size_t> hoveredElementHandle;
    /// The element handle pressed by the current CURSOR_SELECTION_HANDLE gesture
    std::optional<xoj::interaction::ElementHandle> pressedHandle;
    /// The running drag of that handle. Owned by the selection, and gone with the gesture: finished on the release,
    /// cancelled (element put back) whenever the selection lets go of its element before that.
    std::unique_ptr<xoj::interaction::HandleDrag> handleDrag;
    /// The geometry at the press of a running move, resize or rotation, for cancelDrag()
    struct DragStart {
        XojPageView* view;
        double x, y, width, height, rotation;
        xoj::util::Rectangle<double> snappedBounds;
    };
    std::optional<DragStart> dragStart;
    /// Bound linear shapes on sourceLayer that follow this selection live during a move/scale/rotate gesture.
    std::unique_ptr<BindingFollower> follower;
    double relMousePosX{};
    double relMousePosY{};
    double relMousePosRotX{};
    double relMousePosRotY{};

    enum class MoveAxis { None, Horizontal, Vertical };
    MoveAxis moveAxis = MoveAxis::None;
    xoj::util::Point<double> moveStart;
    xoj::util::Point<double> lastMousePos;

    /**
     * Size of the editing handles
     */
    int btnWidth{8};

    /**
     * The source page (form where the Elements come)
     */
    PageRef sourcePage;

    /**
     * The source layer (form where the Elements come)
     */
    Layer* sourceLayer{};

    /**
     * The contents of the selection
     */
    std::unique_ptr<EditSelectionContents> contents;

private:  // HANDLER
    /**
     * The page view for the anchor
     */
    XojPageView* view{};

    /**
     * Undo redo handler
     */
    UndoRedoHandler* undo{};

    /**
     * The handler for snapping points
     */
    SnapToGridInputHandler snappingHandler;

    /// Told that this holds elements of it (ElementHolder)
    Document* document;

    /**
     * Edge pan timer
     */
    xoj::util::GSourceURef edgePanHandler;

    /**
     * Inhibit the next move event after edge panning finishes. This prevents
     * the selection from teleporting if the page has changed during panning.
     * Additionally, this reduces the amount of "jitter" resulting from moving
     * the selection in mouseDown while edge panning.
     */
    bool edgePanInhibitNext = false;

    /// The last drag let go of the selection with the pointer on no page: it goes back where it came from
    bool droppedBesidePages = false;
};
