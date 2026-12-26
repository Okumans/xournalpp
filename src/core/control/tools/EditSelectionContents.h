/*
 * Xournal++
 *
 * The "Model" of a EditSelection
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <memory>         // for unique_ptr
#include <string>         // for string
#include <unordered_map>  // for unordered_map
#include <utility>        // for pair
#include <vector>         // for vector

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "control/ToolEnums.h"               // for ToolSize
#include "gui/widgets/TileSnap.h"            // for DeviceGrid
#include "model/Element.h"                   // for Element::Index, Element
#include "model/ElementContainer.h"          // for ElementContainer
#include "model/ElementGeometry.h"           // for ElementGeometryPtr
#include "model/ElementInsertionPosition.h"  // for InsertionOrder
#include "model/LinkTarget.h"                // for LinkTargetPtr
#include "model/PageRef.h"                   // for PageRef
#include "model/Text.h"                      // for Text::InlineAttribute
#include "model/TextAlignment.h"             // for TextAlignment
#include "undo/UndoAction.h"                 // for UndoAction (ptr only)
#include "util/Color.h"                      // for Color
#include "util/Matrix.h"                     // for Matrix
#include "util/PointerContainerView.h"       // for PointerContainerView
#include "util/Rectangle.h"                  // for Rectangle
#include "util/raii/GSourceURef.h"           // for GSourceURef
#include "util/serializing/Serializable.h"   // for Serializable

#include "CursorSelectionType.h"  // for CursorSelectionType
#include "SelectionTransform.h"   // for SelectionTransform, SelectionFrame

class UndoRedoHandler;
class Layer;
class XojPageView;
class XournalView;
class DeleteUndoAction;
class LineStyle;
class ObjectInputStream;
class ObjectOutputStream;
class Shape;
class XojFont;


namespace xoj::stylebar {
struct StyleEdit;
struct StyleApplyContext;
}  // namespace xoj::stylebar

class EditSelectionContents: public ElementContainer, public Serializable {
public:
    EditSelectionContents(xoj::util::Rectangle<double> bounds, xoj::util::Rectangle<double> snappedBounds,
                          const PageRef& sourcePage, Layer* sourceLayer, XojPageView* sourceView);
    ~EditSelectionContents() override;

public:
    /**
     * Sets the line style for all strokes and shapes, returns an undo action (a single one for strokes and shapes)
     * (or nullptr if nothing is done)
     */
    UndoActionPtr setLineStyle(LineStyle style);

    /**
     * Sets the tool size for pen or eraser, returns an undo action
     * (or nullptr if nothing is done)
     */
    UndoActionPtr setSize(double thicknessPen, double thicknessHighlighter, double thicknessEraser,
                          double thicknessShape);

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
     * Applies a change of the style bar to every element it concerns (shapes, strokes, text boxes: see the fields of
     * StyleEdit), and returns one undo action for all of them (nullptr if nothing changed). The order change is not
     * handled here, see EditSelection::rearrangeInsertionOrder. The frame of the selection is NOT resized.
     */
    UndoActionPtr applyStyleEdit(const xoj::stylebar::StyleEdit& edit, const xoj::stylebar::StyleApplyContext& ctx);

    /// Makes every element a link to `target`, or none of them (nullptr). Returns nullptr if nothing changed.
    UndoActionPtr setLink(const LinkTargetPtr& target);

    /**
     * Whole-box formatting of the text boxes of the selection (the other elements are untouched): one undo action for
     * all the boxes, nullptr if there is no text box or nothing changes. Superscript and subscript exclude each other.
     */
    UndoActionPtr applyTextStyleEdit(const xoj::stylebar::StyleEdit& edit);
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
     * @param orderInSourceLayer: specifies the index of the element from the source layer,
     * in case we want to replace it back where it came from.
     */
    void addElement(ElementPtr e, Element::Index order);

    /**
     * Returns all containing elements of this selection
     */
    auto getElementsView() const -> xoj::util::PointerContainerView<std::vector<Element*>>;

    void forEachElement(std::function<void(const Element*)> f) const override;

    /**
     * Returns the insert order of this selection
     */
    auto getInsertionOrder() const -> const InsertionOrder&;

    /** replaces all elements by a new vector of elements
     * @param newElements: the elements which should replace the old elements
     * */
    void replaceInsertionOrder(InsertionOrder newInsertionOrder);

    /**
     * Returns InsertionOrder of this selection and clears it
     */
    auto stealInsertionOrder() -> InsertionOrder;

    /// Goes on with copies of the elements, one for each of `originals` and in the same order, as if the gestures so
    /// far had been made with them
    void continueWithCopies(InsertionOrder copies, const std::vector<const Element*>& originals);

public:
    /**
     * paints the selection, on a page scaled by `zoom`
     *
     * @param now Where the frame is. During a gesture the elements are not there yet: a picture of them is.
     * @param grid The device pixels of the surface cr is eventually drawn on, so the buffered elements are as sharp as
     *             the page below them
     */
    void paint(cairo_t* cr, double zoom, const SelectionFrame& now, bool isResizing, const xoj::view::DeviceGrid& grid);
    void invalidateRenderBuffer();
    bool hasPendingRescale() const { return static_cast<bool>(this->rescaleId); }

    /// Maximum number of elements for live vector preview (re-wrapping shape labels) during a resize drag.
    /// Above this limit the stretched bitmap is painted instead.
    static constexpr std::size_t PREVIEW_VECTOR_LIMIT = 256;

    /**
     * The geometry of the elements during a selection
     *
     * At each release the elements take the geometry the gestures gave them. Several resizes are not applied one after
     * the other: rounding would add up, and a closed shape at an angle to the frame, which cannot be sheared, would
     * come out differently. So the geometry before the first of them, the base, is put back at each release, and the
     * transformation of all gestures since is applied to it once.
     *
     * A new base starts when an element no longer has the geometry the last release gave it, whoever changed it (a line
     * width, a line style, the font of a label, a plugin). What is not geometry (a color, a link, the order) does not
     * start one. So does everything which makes a new selection or puts the frame around the elements anew: undo and
     * redo, the style bar, adding elements, dragging a handle of a line.
     *
     * A plain move needs no base: the elements are moved as they are, and the frame of the base with them.
     */

    /// Call it when a gesture starts, before the functions below which describe the gesture
    void beginGesture();

    /// What brings the base to the frame `now`
    auto transformFor(const SelectionFrame& now) const -> SelectionTransform;

    struct LabelledShapes {
        std::vector<const Shape*> shapes;
        std::vector<ElementPtr> copies;  ///< Those of the shapes which are no selected elements
    };
    /// The closed shapes with a label, with the geometry of the base: what transformFor() is for
    auto labelledShapesAtBase() const -> LabelledShapes;

    /// A copy of a selected element as a release at the frame `now` would leave it
    auto copyAsShown(const Element& e, const SelectionFrame& now) const -> ElementPtr;

    /**
     * Gives the elements the geometry for the frame `now`. The document must not be locked: this function does that.
     * @param type a move counts as one, even to the very same coordinates of another layer or page
     * @return the undo step, to be added by the caller; nullptr if there is nothing to undo
     */
    [[nodiscard]] auto release(const SelectionFrame& now, CursorSelectionType type, Layer* layer,
                               const PageRef& targetPage) -> UndoActionPtr;

    /// The frame around the elements as they are, i.e. the one of the last release
    auto getFrame() const -> const SelectionFrame& { return this->frame; }

    /// Makes this the frame of the elements as they are, and them the base. Records nothing in the undo history.
    void resetFrame(const xoj::util::Rectangle<double>& bounds, const xoj::util::Rectangle<double>& snappedBounds);

    /// The elements are to be written to the clipboard as if the frame was not turned: it is written beside them
    auto copyUpright(const Element& e) const -> ElementPtr;

private:
    /**
     * Delete our internal View buffer,
     * it will be recreated when the selection is painted next time
     */
    void deleteViewBuffer();

    /// Paints copies of the elements as they are shown, on a page scaled by `zoom`
    void paintShownCopies(cairo_t* cr, double zoom, const SelectionFrame& now) const;
    /// Draws the elements through `matrix` into a new crBuffer
    void renderBuffer(const xoj::util::Matrix& matrix, double zoom, const SelectionFrame& now,
                      const xoj::view::DeviceGrid& grid);

    /// The changes made at a release while the document is locked
    void moveElements(double dx, double dy);
    void transformElements(const SelectionFrame& now);
    /// Remembers the elements as they are as the base
    void takeBase();
    /// The geometry of the elements, in the order of `selected`
    auto rememberElements() const -> std::vector<ElementGeometryPtr>;
    /// Moving, scaling or turning a linear shape unbinds any end attached to a shape outside the selection. Arrows
    /// selected together with their target stay bound.
    auto unbindFromOthers(const PageRef& targetPage) -> UndoActionPtr;

    /// Drops the view buffer and repaints the selection (when there is a view)
    void repaintAfterChange();

    /**
     * Callback to redrawing the buffer asynchrony
     */
    static auto repaintSelection(EditSelectionContents* selection) -> bool;

public:
    /**
     * Gets the original view of the contents
     */
    XojPageView* getSourceView();


    /**
     * Gets the complete original bounding box as rectangle
     */
    auto getOriginalBounds() const -> xoj::util::Rectangle<double>;

public:
    // Serialize interface
    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

private:
    /// The frame when the selection was made, or put around the elements anew
    xoj::util::Rectangle<double> originalBounds;
    /// The frame the elements are at
    SelectionFrame frame;

    /// The upright frame of the base. As long as there are no entries in `remembered`, the elements are the base
    /// themselves, at `frame`, which is not turned.
    xoj::util::Rectangle<double> baseBounds;
    struct Remembered {
        ElementGeometryPtr base;
        ElementGeometryPtr released;  ///< What the last release has made of it
    };
    std::unordered_map<const Element*, Remembered> remembered;

    /// Pixels of crBuffer above which its resolution is reduced: 128 MiB, as much as the PDF cache may use
    static constexpr double MAX_BUFFER_PIXELS = 32.0 * 1024 * 1024;
    /// Longest side of crBuffer in pixels: cairo makes no image above 32767, and the size is rounded up
    static constexpr double MAX_BUFFER_SIDE = 32766.0;

    /**
     * The setting for whether line width is restored after resizing operation (checked at creation time)
     */
    bool restoreLineWidth = false;

    /**
     * The selected element (the only one which are handled by this instance)
     */
    std::vector<Element*> selected;

    /**
     * Mapping of elements in the selection to the indexes from the original selection layer.
     * Defines a insert order over the selection.
     *
     * Invariant: the insert order must be sorted by index in ascending order.
     */
    InsertionOrder insertionOrder;

    /**
     * The rendered elements
     */
    cairo_surface_t* crBuffer = nullptr;
    /// What the elements were drawn through into crBuffer, and at which zoom
    xoj::util::Matrix bufferMatrix;
    double bufferZoom = 1.0;
    /// Where on the page crBuffer is, in pixels at bufferZoom
    int bufferX = 0;
    int bufferY = 0;
    /// The surface scale it was made for. Its pixels may be fewer, see renderBuffer()
    double bufferScale = 1.0;

    /**
     * The source id for the rescaling task
     */
    xoj::util::GSourceURef rescaleId;

    /**
     * Source Page for Undo operations
     */
    PageRef sourcePage;

    /**
     * Source Layer for Undo operations
     */
    Layer* sourceLayer;

    /**
     * Source View for Undo operations
     */
    XojPageView* sourceView;
    XournalView* xournal = nullptr;
};
