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

#include <memory>   // for unique_ptr
#include <string>   // for string
#include <utility>  // for pair
#include <vector>   // for vector

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "control/ToolEnums.h"               // for ToolSize
#include "gui/widgets/TileSnap.h"            // for DeviceGrid
#include "model/Element.h"                   // for Element::Index, Element
#include "model/ElementContainer.h"          // for ElementContainer
#include "model/ElementInsertionPosition.h"  // for InsertionOrder
#include "model/LinkTarget.h"                // for LinkTargetPtr
#include "model/PageRef.h"                   // for PageRef
#include "model/Text.h"                      // for Text::InlineAttribute
#include "model/TextAlignment.h"             // for TextAlignment
#include "undo/UndoAction.h"                 // for UndoAction (ptr only)
#include "util/Color.h"                      // for Color
#include "util/PointerContainerView.h"       // for PointerContainerView
#include "util/Rectangle.h"                  // for Rectangle
#include "util/raii/GSourceURef.h"           // for GSourceURef
#include "util/serializing/Serializable.h"   // for Serializable

#include "CursorSelectionType.h"  // for CursorSelectionType
#include "SelectionTransform.h"   // for SelectionTransform

class UndoRedoHandler;
class Layer;
class XojPageView;
class XournalView;
class DeleteUndoAction;
class LineStyle;
class ObjectInputStream;
class ObjectOutputStream;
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

public:
    /**
     * paints the selection
     *
     * @param grid The device pixels of the surface cr is eventually drawn on, so the buffered elements are as sharp as
     *             the page below them
     */
    void paint(cairo_t* cr, double x, double y, double rotation, double width, double height, double zoom,
               bool isResizing, const xoj::view::DeviceGrid& grid);
    void invalidateRenderBuffer();
    bool hasPendingRescale() const { return static_cast<bool>(this->rescaleId); }

    /// Maximum number of elements for live vector preview (re-wrapping shape labels) during a resize drag.
    /// Above this limit the stretched bitmap is painted instead.
    static constexpr std::size_t PREVIEW_VECTOR_LIMIT = 256;

    /// Returns the affine transform that makeMoveEffective() / applyTransform() apply to every element.
    auto transformFor(const xoj::util::Rectangle<double>& bounds, const xoj::util::Rectangle<double>& snappedBounds,
                      double rotation) const -> SelectionTransform;

    /// Applies the transformation to the selected elements, empties the selection and return the modified elements
    InsertionOrder makeMoveEffective(const xoj::util::Rectangle<double>& bounds,
                                     const xoj::util::Rectangle<double>& snappedBounds, double rotation);

    /// Applies the pending transformation to the elements, which stay in the selection. Follow it with resetFrame():
    /// until then the contents still describe the transformation as pending.
    void applyTransform(const xoj::util::Rectangle<double>& bounds, const xoj::util::Rectangle<double>& snappedBounds,
                        double rotation);

    /// Makes `bounds` and `snappedBounds` the frame the elements are at now: nothing pending any more, no rotation.
    /// Records nothing in the undo history.
    void resetFrame(const xoj::util::Rectangle<double>& bounds, const xoj::util::Rectangle<double>& snappedBounds);

    void updateContent(xoj::util::Rectangle<double> bounds, xoj::util::Rectangle<double> snappedBounds, double rotation,
                       Layer* layer, const PageRef& targetPage, UndoRedoHandler* undo, CursorSelectionType type);

private:
    /**
     * Delete our internal View buffer,
     * it will be recreated when the selection is painted next time
     */
    void deleteViewBuffer();

    /// Paints clones transformed to the current selection frame (unrotated; caller applies rotation).
    void paintTransformedClones(cairo_t* cr, double x, double y, double fx, double fy, double zoom) const;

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
     * Gets the original X of the contents
     */
    double getOriginalX() const;

    /**
     * Gets the original Y of the contents
     */
    double getOriginalY() const;

    /**
     * Gets the complete original bounding box as rectangle
     */
    auto getOriginalBounds() const -> xoj::util::Rectangle<double>;

public:
    // Serialize interface
    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

private:
    /**
     * The original dimensions to calculate the zoom factor for rescaling the items and the offset for moving the
     * selection
     */
    xoj::util::Rectangle<double> originalBounds;
    xoj::util::Rectangle<double> lastBounds;
    xoj::util::Rectangle<double> lastSnappedBounds;

    /**
     * The given rotation. Original rotation should always be zero (double)
     */
    double rotation = 0;
    double lastRotation = 0;  // for undoing multiple rotations during one selection edit.

    /// relativeX / relativeY before the first paint
    static constexpr double UNSET_RELATIVE = -9999999999;
    /// Pixels of crBuffer above which its resolution is reduced: 128 MiB, as much as the PDF cache may use
    static constexpr double MAX_BUFFER_PIXELS = 32.0 * 1024 * 1024;
    /// Longest side of crBuffer in pixels: cairo makes no image above 32767, and the size is rounded up
    static constexpr double MAX_BUFFER_SIDE = 32766.0;

    /**
     * The offset to the original selection
     */
    double relativeX = UNSET_RELATIVE;
    double relativeY = UNSET_RELATIVE;

    /**
     * The setting for whether line width is restored after resizing operation (checked at creation time)
     */
    bool restoreLineWidth;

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
    /// Logical size of crBuffer and the surface scale it was made for. Its pixels may be fewer, see paint()
    int bufferWidth = 0;
    int bufferHeight = 0;
    double bufferScale = 1.0;
    bool bufferMirroredX = false;
    bool bufferMirroredY = false;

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
